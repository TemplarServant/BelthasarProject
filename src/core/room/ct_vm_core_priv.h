// ct_vm_core_priv.h -- what ct_vm.c and the files cut from it share and nothing else reads.
#ifndef CT_CT_VM_CORE_PRIV_H
#define CT_CT_VM_CORE_PRIV_H
#include <stdint.h>
#include "ct_vm_priv.h"

// A program of the script image $7F:2000: its place in the image, and the IP that runs it (an IP counts from $7F:2001).
#define SCRIPT_AT(program) ((program) - FV_SCRIPT_IMAGE)
#define SCRIPT_IP(program) (SCRIPT_AT(program) - 1)
// (`(int)WRAM_AT(name) + k`, below: an int index is added as an int, as the number was, or gcc orders the loops anew.)

// The field's scratch bytes, from $C3 up in its direct page, by what each routine keeps there. Not all of that range is
// scratch: $F8, $FA-$FC and $FE last, and have FV_ / FR_ names of their own.
enum {
  TMP_ACTIVE_LEFT   = 0x01C3,   // the window an object is active in, in tiles: four columns past the camera's left (C0/A8A5, A8D1)
  TMP_ACTIVE_RIGHT  = 0x01C4,   // ...four past its right (C0/A8B1, A8D5)
  TMP_ACTIVE_TOP    = 0x01C5,   // ...two rows above its top (C0/A8BD, A8DD)
  TMP_ACTIVE_BOTTOM = 0x01C6,   // ...and five below its bottom (C0/A8C9, A8E1)
  TMP_DEST_OPERAND  = 0x01D9,   // word: the first operand of ops 0xDF and 0xE1: the location in bits 0-8, the facing above it (C0/3B53, 3B64, 3B6B)
};
// Op 0xB0 / 0xAF's hooks (CtVmPlayerCtlFamily). The lead's arm, C0/3040-3054 ($1100,X = 0, $0138 = 0): C0/9E29's head
// C0/9E84 on this runner's lead-step bookkeeping (the host moved the lead before the pass), the step ticket g_leadTk, and
// the touch probe on the host's latch (CtSceneSetTouchHit): 3054's JSR C0/3154 pre-empts the touched object. The push
// (9E3F) is ctFolInline's, at the end of this visit.
typedef struct { CtScene* sc; int obj; } VmPcCtlCtx;

// ct_vm.c
extern int gLoadPostMode, gLoadPostOn, gLoadPostN, gLoadPostDone;
extern uint8_t gLoadPost[32][4];
extern long gLoadPostCyc[32];
extern int gLoadPostObjsLeft;
extern int g_ctVmItemOps;
extern int g_ctVmAnimOps;
extern int g_ctVmPartyOps;
extern const char *gEnvTrace, *gEnvTraceAll, *gEnvRaceMv;
void dbgFlags(void);
extern uint32_t gSlotSeen[64];
extern int gSlotSeenN;
extern int gAheadStop;
extern int gIrqBeforeFlip;
extern int gFfFadeBegan;
extern int g_initLastOp;
extern int g_leadHeld;
extern double g_leadHeldX, g_leadHeldY;
extern int g_leadPlaceSeq;
extern long gOpCostSum;
extern int gOpCostN;
void vmOpCost(Mem* m, const uint8_t* B, int blen, int addr, int obj);
void runFunc(const uint8_t* B, int blen, int hdr, int obj, int nobj, int start, Mem* mem, CtVmActor* actors, int* explore, int* bright, int* stopAddr, int* stopOp, CtScene* sc);
int ssPushAddr(const CtSS* s);
int ctPartyFollowers(CtScene* sc, int fol[2]);
void ctSetDc(CtScene* sc, int obj, int v);
int fpPtr(CtScene* sc, int obj, int fn);
void reqOp(CtScene* sc, int target, int function, int priority);
int step(CtScene* sc, int obj);
extern int g_carrySong;
extern int g_loadSongPrice;
// ct_vm_tick.c
extern int gLegs;
extern Mem gAheadMem;
// ct_vm_party.c
extern int g_leadDefer, g_leadDeferTick;
extern double g_leadDeferX, g_leadDeferY;
extern int g_leadFromOk, g_leadFromTick;
extern double g_leadFromX, g_leadFromY;
extern int g_leadInstalled, g_leadFromLocked;
void vmTicketStop(CtScene* sc, int o);
int vmPartyWalkOp(CtScene* sc, CtSS* s, const uint8_t* B, int addr, int obj);
extern int g_leadAnimPend, g_leadAnimPendTick;
extern int g_vmBodyLeg;
extern int g_leadAnimRanTick, g_leadHostTick, g_leadHostGateOff;
extern int g_leadTakenTick;
void vmLeadStepAtA810(CtScene* sc, int dropped);
void vmPcCtlLead(void* c, int idx);
void vmPcCtlFollower(void* c, int idx, int member, int adv, int gap);
#endif
