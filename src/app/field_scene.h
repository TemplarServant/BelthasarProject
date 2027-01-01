// field_scene.h - field.c's scene state helpers (field_scene.c): a stage's picture, the VRAM image and its known
// words, the gate warp's buffers, palettes, the door list, the menu panels' poses, the map header's stage, the entry's
// tilemap fill and a fight's sound posts. Moved out of field.c (docs/ROADMAP.md D8). Private to the Belthasar program;
// needs field_main.h before it.
#ifndef CT_FIELD_SCENE_H
#define CT_FIELD_SCENE_H
#include "audio.h"   // CtAudio
#include "field_collide.h"   // Field
#include "seq_pic.h"   // CtSeqPicRec, CtSeqPicArtFn
#include "field_host.h"   // FIELD_WMAX
#include "field_canvas.h"   // CAMW
#include "seq_gwarp.h"   // CtGwarp
#include "room_map.h"
#include "menu_panel_poses.h"
#include "vram_image.h"
#include "door_chest.h"

extern CtSeqStagePic g_stagePic;
extern CtGwarp g_gwarp;
extern uint8_t g_e5Hold[CAMW * CAMH * 3];
extern uint8_t g_gwWram[0x20000];
extern uint8_t g_gwPic[CAMW * CAMH * 3];
extern uint8_t g_fieldCgram[0x200];
extern long g_battleSndFrames;
void fieldRingMenuOpen(int exch, int loader, int mb);
int fieldChestBump(uint8_t* w7, int ci);
void fieldRingDump(const char* pre, int frameNo);
void fieldVramShotDump(const char* pre, int frameNo);
void stagePicOpen(void);
void stagePicFieldRegs(const uint8_t* w);
int fieldPpuField(void* c);
int tallNoStage(void);
void stageWideBegin(int skip, int skipModes, CtSeqPicArtFn art);
void stageWideEnd(void);
int menuExchBusy(void);
void fieldEntryTilemapFill(Field* f, int scene);
void fieldSeedVramTilemaps(Field* f);
void fieldBattleSndPost(CtAudio* a, uint8_t* bs, const char* site, int entry);
int fieldBattleBootPost(CtAudio* audio, CtScene* vm);

// The ROM's byte at o (needs rom, rl in scope): field.c's loader code and here
#define FR(o) CtRomByte(rom, rl, (long)(o))

// field.c's, used here
extern uint8_t g_seqWide[FIELD_WMAX * CAMH * 3];  // a translated stage's picture, wide
extern const CtSeqPic* g_hostSeqMem;
#endif
