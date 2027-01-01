// field_sprite.h - the field's sprites (field_sprite.c): the packed sprite-animation player, the sprite pixel plot
// (priority halves, window clip, stencil against the map), drawSprite, the boot OBJ sheet and the OAM pass
// (fieldOamDraw), plus a few helpers that sat with them. Private to the Belthasar program.
#ifndef CT_FIELD_SPRITE_H
#define CT_FIELD_SPRITE_H
#include <stdint.h>
#include "scene.h"
#include "assets.h"
#include "motion.h"
#include "frame.h"
#include "hdraster.h"
#include "ct_vm.h"   // CtScene

typedef struct { int gen, ai, frame, delay, loops, lastFacing, half; } AnimPlay;
typedef struct { const uint8_t* base; int W, H, camX, camY, cw, ch;   // (W x H: the map, which wraps)
                 const uint8_t* lvl; } CtStencilSrc;   // lvl: the top BG pixel against the sprites on the screen OBJ is on (BG_OBJ_LVL), or NULL
// The stencil's source from the frame's map part: its canvas at its camera, no level map.
static inline CtStencilSrc ctFrameMapStencil(const CtFrameMap* m) {
  CtStencilSrc s = { m->rgb, m->W, m->H, m->camX, m->camY, m->cw, m->ch, NULL };
  return s;
}

extern uint8_t g_bootOam[0x220];
extern uint16_t g_bootVram[0x8000];
extern int g_bootHave;
extern uint8_t g_lowKnown[0x1000];
extern uint8_t g_bg3CharKnown[CT_BG3_CHAR_WORDS];
extern int g_bootSheetDone;
extern const uint8_t* g_ctRingLowKnown;          // (scene.c's: the ring reads g_lowKnown through it)

const uint8_t* animFrames(const uint8_t* an, uint32_t al, int ai, int* n);
int animTickActor(AnimPlay* ap, const uint8_t* an, uint32_t al,
                  int mode, int index, int il, int loops0, int staticF, int gen,
                  int walking, int running, int moveAnim, int facing, int* done);
uint8_t* fieldReadLakeWram(const char* path);
int spritePixels(uint8_t* fb, const uint8_t* idx, const int* box, const uint8_t* pal, const uint8_t* half,
                 int topPrio, int botPrio, int ox, int oy, uint8_t* front, int winClip, uint8_t* allMask,
                 const CtStencilSrc* sten, const CtFrameWindows* fw);
int fieldSpriteLow(const CtFrameWindows* fw, const CtStencilSrc* sten, int px, int py, int p);
int drawSprite(CtAssets* a, uint8_t* fb, uint8_t* idx, uint8_t* pal, int spr, int af, int sx, int sy,
               uint8_t* front, int topPrio, int botPrio, uint8_t* allMask, const uint8_t* shadowRow, const CtStencilSrc* sten,
               const CtFrameWindows* fw);
void fieldLowKnown(int lo, int n, int known);
void fieldCharsKnown(int known);                  // both character ranges, $1000-$1FFF and $5000-$5FFF
void fieldBootObjSheet(const uint8_t* s);
void fieldFrameObjsFill(CtFrameObjs* fo, CtScene* vm, const uint8_t* oamOv, const uint16_t* vramOv,
                        const uint8_t* cgramOv, int boot);
extern CtFrameObjs g_fieldObjs;          // the field's sprite part, as its NMI last shipped it
void fieldObjsShip(CtScene* vm);         // ...filled from the live OAM mirror, upload queue and CGRAM image
void fieldObjIdCheck(const CtFrameObjs* fo, CtAssets* a, int frameNo, int scene);
void fieldPieceIdCheck(const CtFramePieces* fp, const CtFrameObjs* fo, CtAssets* a, int frameNo);   // ...a fight's pieces
// What became of the pass's priority-0/1 pixels, for the traces (CT_ACTDBG): lost to BG1 / BG2, shown where the window
// took them away, on the screen in all; and object `lead`'s own: his pixels shown, and whether every entry of his is 0/1.
typedef struct CtObjCensus { int lead; int cut, win, drawn; int leadShown, leadLow; } CtObjCensus;
int fieldOamX(const CtFrameObj* q, int viewX);
int fieldOamDraw(const CtFrameObjs* fo, uint8_t* fb, uint8_t* front, int viewX, int viewY, int winOn,
                 const CtStencilSrc* sten, CtMotFrame* mot, const CtFrameWindows* fw,
                 CtObjCensus* cen, CtHdFrame* hd);   // (hd: the replaced figures of field_hd.h, or NULL)
void fieldDumpObjRow(CtScene* vm, int o, int frame);
int fieldPrioLayer(int pv);
#endif
