// world_epoch.h -- the Epoch on the overworld map (classes $309E, $42DD, $495E, the lead's modules 2/4/5) (D8). Private to world*.c.
#ifndef WORLD_EPOCH_H
#define WORLD_EPOCH_H
#include <stdint.h>
#include "world.h"
#include "romview.h"   // CtRomByte (owRB)

void owLeadCells(uint8_t* ram);
void owScrollBoth(uint8_t* ram, int vert, uint16_t vel);
void owStoreCamVel(uint8_t* ram, const uint8_t* B);
void owVelZero(uint8_t* B);
int owBoxHit(unsigned ax, unsigned ay, unsigned abox, unsigned bx, unsigned by, unsigned bbox);
int obOmenMarker(uint8_t* ram);
int obBoardManager(uint8_t* ram);
int obLeadModule(uint8_t* ram, uint8_t* B);
void owEpochPose(uint8_t* ram, uint8_t* B);
int obEpoch(uint8_t* ram, uint8_t* B);
int obEpochShadow(uint8_t* ram, uint8_t* B);

static inline uint16_t obW(const uint8_t* p) { return (uint16_t)(p[0] | (p[1] << 8)); }
static inline void obPutW(uint8_t* p, uint16_t v) { p[0] = (uint8_t)v; p[1] = (uint8_t)(v >> 8); }
void obScroll(uint8_t* ram, int bg, int vert, int step);
void leadInit(uint8_t* ram, uint8_t* B);
void leadInstall(uint8_t* B, unsigned id);
void obAnimTick(uint8_t* ram, uint8_t* B);
void obIntegrate(uint8_t* B);
int obRun(uint8_t* ram, uint8_t* B);
int owEventMember(uint8_t* ram, uint8_t* B, int slot);
unsigned owRomW(unsigned bankC2off);
void owVehicleAboard(uint8_t* ram);
void owVehicleLeave(uint8_t* ram, uint8_t* B, int lead);
void obWrapWorld(uint8_t* B);                              // C2/1CB8
void obNeg32(uint8_t* frac, uint8_t* iw);                  // C2/1C84/1C9E
extern const uint8_t* g_owRom;   // the host's ROM image (CtWorldSetRom)
extern long g_owRomLen;
static inline uint8_t owRB(long o) { return CtRomByte(g_owRom, g_owRomLen, o); }
unsigned leadWalkId(unsigned at);      // C2:397F, the lead's walk ids (world.c)

extern CtWorldStream* g_obStream;
extern CtSoundPort g_owSound;
extern CtWorldLeadSlotFn g_owLeadSlot;
extern void* g_owLeadSlotCtx;
extern int g_owResumeBlock;
extern int g_owSuspendNmis;
void obAllocNative(uint8_t* ram, const uint8_t* B, uint16_t cls);
int obClass7849(uint8_t* ram, uint8_t* B);
int obFade(uint8_t* ram, uint8_t* B, uint16_t cls);
int obFollower(uint8_t* ram, uint8_t* B);
int obMosaic(uint8_t* ram, uint8_t* B, uint16_t cls);
int obPalRow(uint8_t* ram, uint8_t* B);
int obRowFade(uint8_t* ram, uint8_t* B);
int obVramUp(uint8_t* ram, uint8_t* B);
void owScrollWord(uint8_t* ram, int bg, int vert, int step);
int owBg3Drift(CtWorldCam* c, uint8_t* ram, uint16_t cls, uint8_t* B);
void owBg3WaveTick(CtWorldCam* c, const uint8_t* ram, uint8_t* wr);
void owDispatchScratch(uint8_t* ram, int bg, int step);
enum { OW_QUARTER_TURN = 0x100 };   // owSine's steps in a quarter of a turn
int owSine(int i);
void owStepH(CtWorldStream* st, uint8_t* ram, int bg, int step);
void owStepV(CtWorldStream* st, uint8_t* ram, int bg, int step);

const uint8_t* ctWorldAnimRom(uint8_t bank, uint16_t pc);
void folDecide(uint8_t* ram, uint8_t* B);
void folDecidePath(uint8_t* ram, uint8_t* B);
void folDelta(uint8_t* B);
void folFaceFromVel(uint8_t* B);
void folPhase(uint8_t* ram, uint8_t* B, int ph);
void folStand(uint8_t* ram, uint8_t* B);
void folVelX(uint8_t* B);
void folVelY(uint8_t* B);
void folWalkArm(uint8_t* ram, uint8_t* B);
uint16_t stepWrap(uint16_t v, int dir, uint16_t limit);

extern void (*g_owIrisCircle)(uint8_t* wram128, uint8_t arg);   // C3/0077, the host's (CtWorldSetIrisCircle)

void owFarLzTo(uint8_t* ram, uint8_t bank, uint16_t dst, uint16_t tbl, uint16_t x);   // C3/0002 far decompress (world.c)

#endif
