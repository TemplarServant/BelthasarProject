// world_load.h - a world map's load (world_load.c): its data into WRAM and VRAM, the party's sprites, the entry and its song, and the
// rebuild after a menu, the time gauge or the map.
#ifndef CT_WORLD_LOAD_H
#define CT_WORLD_LOAD_H
#include <stdint.h>
#include "assets.h"   // CtAssets
#include "world_state.h"

extern int g_owObjFromCapture;
extern int g_owCaptureStart;
// The overworld's palette part (frame.h CtFramePalette): World.cgw, word for word and as RGB888, filled wherever cgw is
// written (worldPalRefresh: the NMI's upload C2/01A6, the loader's DMA, a capture's seed). The picture's only colours.
extern CtFramePalette g_owFramePalette;
void worldPalRefresh(World* w, int from, int to);
int worldInit(uint8_t* wram, CtAssets* a, World* w, int id);
void worldReloadVram(CtAssets* a, World* w);
void worldReloadMenuScratch(CtAssets* a, World* w);
void worldUploadQueueEmpty(uint8_t* wr);   // C2/03EF
int owBootstrapObjects(void);
long owBlackOmenCyc(World* w);
void worldEnterAt(World* w, int px, int py);
void worldOverlayIntroSeed(World* w);
extern struct CtWipeStory g_owWipeStory;   // the overworld's wipe as it was stepped (wipe.h)
int owWindowCallHook(uint8_t* ram128, uint32_t target);
// The entry has emptied the draw list: the program that shows the world latches its picture here (NULL: none).
extern void (*g_ctWorldEntered)(World* w);

#endif
