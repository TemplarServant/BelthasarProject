// world_state.h - the world map that is open, beside its WRAM (world_load.c): its VRAM, camera, tilemap stream, colours and what the
// NMI latched of them for the picture.
#ifndef CT_WORLD_STATE_H
#define CT_WORLD_STATE_H
#include <stdint.h>
#include "world.h"
#include "frame.h"   // CtFrameWorldFigs, CtFramePalette

// ---- Overworld mode: a field 'world' exit switches here; talk on a location-entry record loads that field
// scene. State from CT_ASSET_WORLD. ----
typedef struct {
  uint8_t* wram; uint8_t* vram;      // synthetic views the world engine reads
  CtWorldCam cam;
  // What the NMI latched for the picture (C2/01DA-0211 writes BG1-3 HOFS/VOFS from the $20.. shadows before the object
  // pass at C2/0333): the camera the last pass left. worldCompose draws with these once haveShow is set.
  CtWorldShow camShow; int haveShow;
  CtWorldStream stm;
  uint16_t cgw[256];                 // CGRAM as the NMI uploaded it from the shadow $0920 (C2/01A6); the picture reads
                                     //   it as the frame's palette part (g_frame.worldPalette, worldPalRefresh)
  int have;
  uint8_t world;                     // world index (era tag)
  int extOn;                         // 1999 A.D. (world 7): the sides past its map show another era's geography (a mod)
  const uint8_t* extSrc[8][2];       // (each world's block grids in the assets, BG1 / BG2: the fill's possible sources)
  int owLastDesc;                    // CT_OWDBG: the last pose descriptor printed
  int owDescPrev;                    // the lead block's descriptor one compose ago: C2/0CEA's OAM shadow built in NMI N
                                     //   is DMA'd at NMI N+1 (C2/0184 runs before the object pass), so the raster
                                     //   shows the previous frame's pose
  int owFlipF[8], owFlipD[8], owFlipN, owComposeN;   // the first visible pose changes (frame, descriptor)
  // the pristine flock snapshot, restored on each world entry (the spawner object then launches the birds, world.c
  // obNative 754D/7598)
  uint8_t objSnap[0x1000];           // pristine packed object blocks (base = the interactive seed)
  uint8_t introSnap[0x1000];         // the new-game intro object blocks (flock and fair spawner master);
  int haveIntroSnap;                 //   overlaid on $0B30 only for the --newgame 496-pan entry
  int haveBg3;                       // fmt 4: BG3 ocean/cloud layer present
  uint8_t oamShow[0x220];            // the OAM the raster shows: the shadow C2/0CEA built LAST frame, DMA'd by C2/0184
  CtFrameWorldFigs figShow;          // the figures of that build (world.h CtWorldOamFigs)
  CtWorldPiece wideShow[CT_OW_WIDE_MAX]; int wideShowN;   // every piece of that build, uncut (the widescreen)
  uint8_t cmath[5];                  // fmt 5: the $0045-$0049 colour-math shadows (CGWSEL, CGADSUB,
  int haveCmath;                     //   fixed B/R/G) this world's load script sets -- applied at
} World;
#endif
