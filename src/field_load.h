// field_load.h - the field's location load (field_load.c): fieldLoad (the scene's map, planes, objects and camera
// from the ROM or a seed's WRAM), the exit staging C0/9CF5 and the exit plane C0/A66B, the treasure probe in front of
// the lead, and the debug captures and byte watch that sat with them. Private to the Belthasar program.
#ifndef CT_FIELD_LOAD_H
#define CT_FIELD_LOAD_H
#include <stdint.h>
#include "assets.h"
#include "field_collide.h"
#include <stddef.h>

extern char g_chestMsg[96];            // the chest's message line (fieldTreasureProbe)
extern int  g_chestMsgLen, g_chestMsgSeq, g_chestUp;
extern int g_arrivalFromSpawn;         // a cold start: fieldLoad seeds $0102/$0103 from the spawn it computes

void fieldStageExit(int sceneNo, int idx);
void fieldExitPlaneWram(uint8_t* s, int loc);
int fieldTreasureProbe(Field* f, int loc, double px, double py, int pfac);
int fieldDebugNextCapture(void);
void fieldDebugLogCapture(int n, const char* what, int frameNo, const uint8_t* w, double px, double py, const char* notARoom);
void fieldByteWatch(int frameNo);
extern int g_stateHashOn;                                   // CT_STATEHASH is set
void fieldStateHash(int frameNo);                           // a line of it: the frame that ends
void fieldStateHashPicture(const uint8_t* fb, size_t n);    // ...and the picture it showed
int fieldLoad(CtAssets* a, Field* f, int scene, const uint8_t* gmem);

extern int g_wramLifeOn;               // --wramlife / CT_WRAMLIFE: probe the $7E lifetime per load

// field.c's, used here
extern int g_sheetSeeded;              // the base sheets are seeded once
extern int g_itemDemo;                 // --itemdemo / CT_ITEMDEMO
int fieldLocationSong(int loc);
void fieldMapBuildA33B(uint8_t* s, int loc);
void fieldMapBuildPart(uint8_t* s, int loc, int part);
void fieldMapHeaderStage(uint8_t* s, int loc);
void fieldBgAnimLoad(uint8_t* s, int loc);
#endif
