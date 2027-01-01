// ct_vm.c -- the room's event script: its ops' dispatch, a visit's step, the scene made from the location's script.
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include "field_ops.h"
#include "ct_need.h"
#include "battle_ram.h"
#include "field_ram.h"
#include "ct_vm_mover.h"
#include "ct_vm_wram.h"
#include "ct_vm_objload.h"
#include "bank7f_ram.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "lz.h"
#include "field_cost.h"     // ct_vm_op_cycles: the load's object pass, op by op
#include "tables/ct_regroup.h"          // baked ROM battle-RETURN regroup script templates (tools/_gen_regroup.py)
#include "ct_vm_core_priv.h"
#define CTPI 3.14159265358979323846

// ---- Sound sink (ct_vm.h; disasm/notes/audio_commands.md sec. 6) ----
// The VM stages sound commands in WRAM at $1E00-$1E03 as the ROM does, then hands off through this hook
// (the C analogue of `JSL $C7:0004`). The mailbox stays in WRAM because $1E03 persists across commands.
static CtSoundPort gSoundSink;
void CtSceneSetSoundSink(const CtSoundPort* sink) {
  if (sink) gSoundSink = *sink;
  else memset(&gSoundSink, 0, sizeof gSoundSink);
}
// The load's last sound JSLs: the scripts' init (C0/5709) and obj0's slot 1 (C0/56C8 -> C0/595C) run at the load's end
// with the NMI off. With CtSceneLoadPostsMode on they are queued here, each with the object pass's cycles so far, and
// CtSceneLoadPostsFlush posts them; the load's own song post (C0/1B8B) is not queued. overworld_entry_sound.md,
// field_load_cost.md.
int gLoadPostMode = 0, gLoadPostOn = 0, gLoadPostN = 0, gLoadPostDone = 0;
uint8_t gLoadPost[32][4];
long gLoadPostCyc[32];
// The walk's legs that the ROM runs AFTER a queued JSL though the host counts them in the load's total: the heads and
// tails of the objects the init runner has still to visit (C0/58ED-5924, 460 each: field_cost.c's `objects`), and the
// constant instructions from the runner's end to C0/2848 (C0/5924's BRL, C0/56C8-56D3, C0/28AA: 2160, the remainder of
// the cartridge's C0/9DC3 -> C0/2848 over the walked C0/9DC3 and C2/8004 on route legs 47 and 63).
int gLoadPostObjsLeft = 0;
#define LOAD_POST_HEAD 460L
#define LOAD_POST_TAIL_FIXED 2160L
void CtSceneLoadPostsMode(int on) { gLoadPostMode = on ? 1 : 0; }
int  CtSceneLoadPostsPending(void) { return gLoadPostN - gLoadPostDone; }
long CtSceneLoadPostCycles(int k) { k += gLoadPostDone; return (k >= 0 && k < gLoadPostN) ? gLoadPostCyc[k] : -1; }
static uint8_t vmSoundPort(int k) {
  return gSoundSink.port ? gSoundSink.port(gSoundSink.ctx, k) : 0;   // no APU -> 0 -> waits pass
}
static uint8_t vmSoundPortHook(void* ctx, int k) { (void)ctx; return vmSoundPort(k); }   // ops ED / EE

// op lengths (assets/script.py OPLEN); the 5 variable ops are handled in opLen().
static const uint8_t OPLEN[256] = {
  1,1,3,3,3,3,3,3,1,1,2,2,2,2,2,1,
  2,2,5,6,5,5,5,1,3,2,3,1,2,1,2,2,
  2,4,4,3,3,2,2,3,3,2,1,1,3,2,1,3,
  2,2,1,2,2,2,2,2,2,2,3,2,2,3,3,2,
  2,2,2,2,2,3,3,1,5,5,5,6,5,5,1,3,
  4,3,3,4,4,2,4,1,4,4,2,3,1,3,3,3,
  4,3,1,3,3,3,3,3,1,3,1,3,1,1,5,3,   // 0x60 = 4: C0/6AC9 reads a WORD at ip+1 and the local at ip+3, then INY x3
  3,2,2,2,3,2,2,2,3,1,4,5,2,2,1,2,
  2,2,2,3,2,1,1,2,1,2,2,3,3,5,2,2,
  1,1,3,1,2,2,3,3,3,3,4,1,3,3,2,2,
  3,3,1,1,1,1,2,2,2,2,2,2,2,2,1,1,
  1,1,1,1,1,2,2,3,4,1,1,2,1,1,1,1,   // 0xB7 ANIMEREPEAT = op + anim + count (the handler reads B[+1]/B[+2])
  3,2,2,3,3,2,1,2,2,3,2,2,4,3,3,3,
  2,2,3,2,2,3,2,3,3,7,1,1,5,5,5,5,
  5,5,5,2,8,8,5,3,2,1,2,3,4,1,1,1,
  2,1,1,1,2,1,1,1,1,1,1,1,1,2,18,1,
};

int opLen(const uint8_t* b, int o) {
  uint8_t op = b[o];
  if (op == FOP_COPY_BYTES) return 4 + (b[o + 4] | (b[o + 5] << 8));
  if (op == FOP_PALETTE_COLOR_EFFECT) { uint8_t cm = b[o + 1]; if (cm & 0x40) return 6; if (cm & 0x80) return 3 + (b[o + 3] | (b[o + 4] << 8)); return 2; }
  if (op == FOP_OBJ_COLOR_EFFECT) { uint8_t c = b[o + 1]; if (c == 0) return 2; if (c == 0x20 ||
      c == 0x30) return 4; if (c >= 0x40 && c < 0x60) return 5; if (c >= 0x80 &&
      c < 0x90) return 2 + (b[o + 2] | (b[o + 3] << 8)); return 2; }
  if (op == FOP_FADE_COLOR_MATH) return b[o + 1] == 0 ? 2 : 3;
  if (op == FOP_SCREEN_MODE) return (b[o + 1] == FOP_SCREEN_MODE_IRIS_OPEN || b[o + 1] == FOP_SCREEN_MODE_CIRCLE_OPEN) ? 5 : 2;
  if (op == FOP_ADD_GOLD || op == FOP_REMOVE_GOLD) return 3;  // ADD/SUB GOLD: op + 2-byte amount (C0/385B/3874)
  if (op == FOP_IF_HAS_GOLD) return 4;             // CHECK-GOLD: amount + 1-byte jump (C0/3827)
  return OPLEN[op];
}

// $C1 item/gold family ops this runner has executed. CT_BAGDUMP (the host) prints it so the check
// `field-item-op-live-vm` can tell an inventory that ran no item ops from one that did.
int g_ctVmItemOps;
int g_ctVmAnimOps;   // liveness: anim-family ops the live VM ran through the shared body (CtVmAnimFamily)

// Same, for the $C2 party/roster family (ops 0xCF/0xD0/0xD1/0xD7/0xF8/0xF9/0xFA).
int g_ctVmPartyOps;

// Debug env vars, read once on first use instead of per op / per frame.
static int gDbgInit;
const char *gEnvTrace, *gEnvTraceAll, *gEnvRaceMv;
static int gEnvTraceObj, gEnvTraceAllObj;
void dbgFlags(void) {
  if (gDbgInit) return;
  gDbgInit = 1;
  gEnvTrace = getenv("CT_VMTRACE"); gEnvTraceObj = gEnvTrace ? atoi(gEnvTrace) : 0;
  gEnvTraceAll = getenv("CT_VMTRACE_ALL"); gEnvTraceAllObj = gEnvTraceAll ? atoi(gEnvTraceAll) : 0;
  gEnvRaceMv = getenv("CT_RACEMV");
}

// (the WRAM image's life: cold init, the location load's clears, CT_WATCH, the CtWram API and the opened-door list: ct_vm_wram.c)

// The party-slot indirection, in one place: vm_ops_move.c's ctVmPartySlotTarget answers (graded by --sweepops for
// ops 0x22/0x24/0xA9). CT_SLOTTRACE prints each distinct (op, n, result) once (see docs/DEBUG_SURFACE.md).
static int gSlotTrace = -1;
uint32_t gSlotSeen[64];
int gSlotSeenN;
int vmSlotTarget(Mem* m, int op, int n) {
  int off = ctVmPartySlotTarget(m->s, n);
  if (gSlotTrace < 0) gSlotTrace = getenv("CT_SLOTTRACE") ? 1 : 0;
  if (gSlotTrace) {
    uint32_t key = ((uint32_t)op << 16) | ((uint32_t)(n & 0xFF) << 8) | (uint32_t)(off & 0xFF);
    int k = 0;
    for (; k < gSlotSeenN; k++) if (gSlotSeen[k] == key) break;
    if (k == gSlotSeenN && gSlotSeenN < (int)(sizeof gSlotSeen / sizeof gSlotSeen[0])) {
      gSlotSeen[gSlotSeenN++] = key;
      printf("slotop: op=%02X n=%02X -> $%04X=%02X obj=%d\n", op, n, FV_PARTY_LEAD + n, off, off / 2);
    }
  }
  return off;
}

// The seven one-byte PC loaders that hardwire their char id (the C0:5D6E jump table, each handler's immediate): ops 57
// 5C 62 6A 68 6C 6D -> C0/41E4 41EC 41F4 4204 41FC 420C 4214 = ids 0-6, Crono Marle Lucca Robo Frog Ayla Magus. Not
// monotonic in the opcode (0x68 is Frog, 0x6A is Robo). pc_loader_id_map_swap.md.
static int pcSprite(uint8_t op) {
  switch (op) { case FOP_LOAD_CRONO: return 0; case FOP_LOAD_MARLE: return 1; case FOP_LOAD_LUCCA: return 2;
      case FOP_LOAD_ROBO: return 3;
    case FOP_LOAD_FROG: return 4; case FOP_LOAD_AYLA: return 5; case FOP_LOAD_MAGUS: return 6; default: return -1; }
}
// Exposed so --vm can print the map: the packed actor table in ct_assets.dat comes from assets/script.py's
// own copy, so comparing the two sides alone cannot catch a mistake both share.
int CtScenePcLoaderId(int op) { return pcSprite((uint8_t)op); }

// ---- Ops 0x81/0x82/0x83: the per-object WRAM the loaders write (C0/4476 / C0/4590 / C0/46DF, shared C0/4557) from the
// 5-byte sprite header [gfx, assembly, palette, anim, size], and the gfx allocator C0/5C90 they feed. The battle staging
// (C0/0557) reads these bytes from the $7E image. Without a ROM image (CtSceneSetRomImage) fresh loads leave them 0.
// object_loader.md.
const uint8_t* gEnemyRecTab; int gEnemyRecLen;
void CtSceneSetEnemyRecTable(const uint8_t* tab, int len) { gEnemyRecTab = tab; gEnemyRecLen = len; }
const uint8_t* gRomImg; long gRomImgLen;
void CtSceneSetRomImage(const uint8_t* rom, long len) { gRomImg = rom; gRomImgLen = len; }
// `JSL FD/C2C1`, the field's HDMA table builder (src/core/room/hdma_table.c, disasm/notes/field_hdma_tables.md): writes one
// of the two table sets from the WRAM and flips $0153 bit 0. With no ROM image only the flip is done.
int gE0CWait;                                   // C0/21E1's entry 0C (C0/264F): below, with ctEntry0CFrame
int gAheadSpec;   // the next pass is running on a copy (CtSceneHdmaAheadFrame): no host work, no counters
int gAheadStop;   // ...and it met a JSL C7:0004 it cannot price (the host's SPC): the pass is taken as far as that visit
int gHdmaBuilt;                                  // the tables in $7F are a builder's (CtScenePubCounter)
int gIrqBeforeFlip; // the line-211 IRQ came before this tick's FD/C2C1 (a song's JSL came back after it)
int CtSceneIrqBeforeFlip(void) { return gIrqBeforeFlip; }
int gFfFadeBegan;   // this tick's pass took op 0xFF's first `DEC $19` (a static: CtScene's layout is the .state's)
// ---- Frame legs switch (disasm/notes/frame_wiring.md) ----
// C0/A810's four per-object legs (C98A / A98A / AB45 / A9CD), the A88D edges, C0/CA76's drain and C0/B271's draw pass
// are one chain, on together or not at all. On by default; `CT_FRAMELEGS=0` turns them off. The field frame does not run
// while the overworld owns $7E:0B30-1B2F (`!inWorld`).
static int gLegs = -1;
int legsOn(void) {
  if (gLegs < 0) { const char* e = getenv("CT_FRAMELEGS"); gLegs = (e && *e == '0') ? 0 : 1; }
  return gLegs;
}

// (the OBJ palette allocator (C0/7170 / C0/734C) and the object loaders' WRAM mirrors (ops 0x57-0x6D, 0x80-0x83): ct_vm_objload.c)

// ---- The four staging sound ops, shared by the runtime step and the load's init pass ----
// $ED/$EE are not here: they are the two wait ops (their handlers do not advance the IP while the condition
// is unmet), and the init pass has no visit to yield, so runFunc steps over them.
static int vmSoundPostMem(Mem* mem, int blen, int startLine);
// One JSL of a sound op, accumulated: the frames it cost add up, the line it returned on is where the
// next JSL of the same visit begins (op 0xEB posts three in a row).
static int vmSoundPostAcc(Mem* mem, int blen, int* ln, int* fr) {
  int r = vmSoundPostMem(mem, blen, *ln);
  if (r < 0) return 0;
  *fr += r >> 10; *ln = r & 1023; return 1;
}
// The four staging ops E8 / EA / EB / EC run vm_ops_sound.c's CtVmSoundFamily, the graded body (F11): the $1E00 mailbox, the $29AE
// song shadow, the $C7 IP spill; each JSL $C7:0004 is this file's priced driver post (vmSoundPostAcc), which always lets the
// handler go on. Returns the frames and raster line the posts cost (fr * 1024 + line), -1 with no priced sink.
typedef struct { Mem* mem; int blen, ln, fr, seen; } VmSoundCtx;
static int vmSoundPostHook(uint8_t* r, void* ctx) {
  VmSoundCtx* c = (VmSoundCtx*)ctx; (void)r;              // $00:1E00 mirrors $7E:1E00 (m->s)
  c->seen |= vmSoundPostAcc(c->mem, c->blen, &c->ln, &c->fr);
  return 1;
}
static int vmSoundStage(Mem* mem, int blen, const uint8_t* B, int hdr, int addr, int startLine) {
  VmSoundCtx c = { mem, blen, startLine, 0, 0 }; CtHRet h;
  CtVmSoundFamily(mem->s, B - hdr, addr + hdr, vmSoundPostHook, &c, &h);
  return c.seen ? (c.fr * 1024 + c.ln) : -1;              // -1: no priced sink (ct.exe without audio, CT_NOAUDIO)
}

// The renderer's view of an object's scripted animation, derived from the bytes the anim family writes
// ($1780/$1781/$1680/$1681/$1301,X and $7F0B01,X). The mode is $1780,X alone, as C0/CB3A and C0/CBF2 branch
// (anim_drain_cad9.md sec. 4); $1680 = $FF (C0/2F87) is 'no anim', surfaced as -1. animBusy is for C-side readers only
// (the VM tests the byte, C0/2EA2). anim_family_delegation.md.
void ctAnimSyncActor(CtVmActor* a, const uint8_t* w, int x) {
  uint8_t am = w[FV_OBJ_ANIM_PLAY + x], aid = w[FV_OBJ_ANIM_ONCE_ID + x], b01 = w[FV_OBJ_ANIM_OP_STATE + x], a1680 = w[FV_OBJ_ANIM_MODE + x];
  int idx = (a1680 == 0xFF) ? -1 : a1680;
  if (am == 3) { a->animMode = 3; a->animStatic = w[FV_OBJ_STATIC_FRAME + x]; a->animIndex = idx; }
  else if (am == 1) { a->animMode = 1; a->animIndex = a1680; a->animSeedFrame = (int)w[FV_OBJ_ANIM_PHASE + x]; }
  else if (am == 2) {
    a->animMode = 2; a->animIl = aid; a->animIndex = idx;
    if (b01 >= 2) a->animLoops = b01;                  // the armed count: 2 for 0xAB, operand+1 for 0xB7
    a->animSeedFrame = (int)w[FV_OBJ_ANIM_PHASE + x];             // the ROM step cursor (0 on a fresh arm)
  } else { a->animMode = 0; a->animIndex = a1680; }
  a->animBusy = (am == 2 && b01 >= 2) ? 1 : 0;
}

// The shared bodies with no C mirror, one dispatch for both runners of this file (step() and the init pass runFunc);
// each is move.c's body. The init runner C0/58ED dispatches through the same table C0/5D6E as the event runner and
// ignores the carry (disasm/notes/live_vm_op_gaps.md). `B` is the body, `hdr` its header length; returns 1 if the op was
// one of them (*h = IP, carry).
static int vmSharedOp(Mem* m, const uint8_t* B, int hdr, int addr, int obj, CtHRet* h) {
  uint8_t* r = m->s; const uint8_t* S = B - hdr; int ip = addr + hdr, X = obj * 2, n = (int)gRomImgLen;
  if (B[addr] == FOP_GET_PARTY_TILE) (void)vmSlotTarget(m, 0x22, B[addr + 1]);  // CT_SLOTTRACE's line for 65F4 LDA $97,X (no effect)
  return CtVmResultFamily(r, gRomImg, n, S, ip, X, h) || CtVmObjQueryFamily(r, gRomImg, n, S, ip, X, h)
      || CtVmObjBranchFamily(r, gRomImg, n, S, ip, X, h) || CtVmPadBranchFamily(r, gRomImg, n, S, ip, X, h)
      || CtVmCaptionFamily(r, gRomImg, n, S, ip, X, h) || CtVmPalOp33(r, gRomImg, n, S, ip, X, h)
      || CtVmRandOp7F(r, gRomImg, n, S, ip, X, h) || CtVmScrollFamily(r, gRomImg, n, S, ip, X, h)
      || CtVmJumpCmpFamily(r, gRomImg, n, S, ip, X, h) || CtVmWramOpFamily(r, gRomImg, n, S, ip, X, h)
      || CtVmWaitFamily(r, gRomImg, n, S, ip, X, h) || CtVmStageFamily(r, gRomImg, n, S, ip, X, h)
      || CtVmYieldFamily(r, gRomImg, n, S, ip, X, h) || CtVmBattleReqFamily(r, gRomImg, n, S, ip, X, h)
      || CtVmChangeLocNow(r, gRomImg, n, S, ip, X, h) || CtVmMenuReqFamily(r, gRomImg, n, S, ip, X, h);
}
// 0x89/0x8A (C0/4B49 / 4B58): vm_ops_object.c's CtVmSpeedFamily writes $1A00,X, the byte C0/ACFD reads (AD05).
static void vmSpeedOp(Mem* m, const uint8_t* B, int hdr, int addr, int obj) {
  CtHRet h; CtVmSpeedFamily(m->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, obj * 2, &h);
}
// Two shared bodies that have C mirrors here, so each runner calls these instead of vmSharedOp.
// 0x0A/0x0B/0x0C (C0/6254 / 6269 / 6282): vm_ops_object.c's CtVmObjEnableFamily writes the target's $1100/$1A81 (kill) or its
// $1000 bit 7 (the cadence pause the queue build C0/59EC and the activate guard C0/5AD1 read); the C fields follow.
// The carry is the ROM's: 0x0B on itself ends the visit (627A CPX $6D / 627E CLC).
static void vmObjEnableOp(Mem* m, CtVmActor* actors, int nobj, const uint8_t* B, int hdr, int addr, int obj,
                          CtHRet* h) {
  uint8_t op = B[addr]; int t = B[addr + 1] / 2;
  CtVmObjEnableFamily(m->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, obj * 2, h);
  if (t >= nobj) return;
  if (op == FOP_REMOVE_OBJECT) { actors[t].dead = 1; actors[t].draw = 1; }
  else actors[t].cadPause = (m->s[FV_OBJ_SCHED_PERIOD + t * 2] & 0x80) ? 1 : 0;
}

// 0x90 / 0x91 / 0x7E / 0x7C / 0x7D (C0/4CD5 .. 4CF9): vm_ops_object.c's CtVmShowFamily writes $1A81 of the object (or of the
// operand's, 7C / 7D); the C field `draw` follows (0 shown / 1 hidden / 2 removed). gate_scene113_hidden_portal.md.
static void vmShowOp(Mem* m, CtVmActor* actors, int nobj, const uint8_t* B, int hdr, int addr, int obj) {
  uint8_t op = B[addr]; CtHRet h;
  CtVmShowFamily(m->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, obj * 2, &h);
  int t = (op == FOP_SHOW_OBJECT || op == FOP_HIDE_OBJECT) ? B[addr + 1] / 2 : obj;
  if (t < nobj) actors[t].draw = (op == FOP_SHOW || op == FOP_SHOW_OBJECT) ? 0 : (op == FOP_HIDE || op == FOP_HIDE_OBJECT) ? 1 : 2;
}

int g_initLastOp = -1;   // C0/5906 TXY: the offset of the last op the init runner dispatched (C0/56CB's Y)
// A script op wrote the lead's words $1800/$1880 at run time (8B C0/4B74, 8C C0/4BC3, 8D C0/4C31 / 4C3D): counted, so the
// host's copy of his position (the host's px / py) follows the ROM's only storage before its next step.
// The lead's step not yet in his words: C0/881E leaves it in $1D32 / $1D33 and C0/A810 adds it after the event pass, so all
// that runs between, a pass parked in a song's upload for frames included, reads $1800 / $1880,X without it.
int g_leadHeld;   // his object + 1; 0 = none
double g_leadHeldX, g_leadHeldY;
int g_leadPlaceSeq = 0;
int CtSceneLeadPlaceSeq(void) { return g_leadPlaceSeq; }
// The object pass's CPU time: while a location load runs its scripts' init (C0/5709) and obj0's slot 1 (C0/595C), every
// op is priced as the ROM runs it (CT_VM_DISPATCH + field_cost.c ct_vm_op_cycles) into g_ctLzSpriteCycles. gOpCostWhy
// names the first op priced on a path the walk does not decide. The host turns pricing on (CtSceneLoadOpsPriced).
// field_load_cost.md.
static int gOpCostOn = 0, gOpCostMode = 0;
void CtSceneLoadOpsPriced(int on) { gOpCostMode = on ? 1 : 0; }
static const char* gOpCostWhy = NULL;
long gOpCostSum = 0;
int gOpCostN = 0;   // (the ops' share and count, for CT_LOADCOST)
void vmOpCost(Mem* m, const uint8_t* B, int blen, int addr, int obj) {
  if (!gOpCostOn || !gRomImg) return;
  long c = CT_VM_DISPATCH + ct_vm_op_cycles(gRomImg, gRomImgLen, m->s, B, blen, addr, obj, &gOpCostWhy);
  g_ctLzSpriteCycles += c; gOpCostSum += c; gOpCostN++;
  if (getenv("CT_OPCOST_TRACE")) fprintf(stderr, "opcost obj%d @%04X op %02X %ld\n", obj, addr, B[addr], c);
}
const char* CtSceneLoadCostWhy(void) { return gOpCostWhy; }
long CtSceneLoadOpCycles(int* n) { if (n) *n = gOpCostN; return gOpCostSum; }
// The init pass (C0/58ED): runs object `obj`'s function at `start`, updating the actor states. Stops at the
// end-of-walk ops (00, AF, B0, B2).
void runFunc(const uint8_t* B, int blen, int hdr, int obj, int nobj, int start, Mem* mem,
                    CtVmActor* actors, int* explore, int* bright, int* stopAddr, int* stopOp, CtScene* sc) {
  CtVmActor* a = &actors[obj];
  int addr = start, ops = 0, ps;
  CtHRet sh;
  if (stopAddr) { *stopAddr = -1; *stopOp = -1; }
  static int initDbg = -1;                            // CT_INITDBG=<obj>: trace the create-time fn0 walk
  if (initDbg < 0) { const char* e = getenv("CT_INITDBG"); initDbg = e ? atoi(e) : -1; }
  while (addr >= 0 && addr < blen && ops < 6000) {
    uint8_t op = B[addr];
    if (op != FOP_RETURN) g_initLastOp = addr;         // 5900 BEQ / 5906 TXY: every dispatched op
    if (op != FOP_RETURN) vmOpCost(mem, B, blen, addr, obj); // 5910 JSR ($5D6E,X): what it costs, before it runs
    if (initDbg == obj)
      fprintf(stderr, "[init obj%d] @%04X op=%02X (%02X %02X %02X)" "\n", obj, addr, op,
              addr + 1 < blen ? B[addr + 1] : 0, addr + 2 < blen ? B[addr + 2] : 0, addr + 3 < blen ? B[addr + 3] : 0);
    int ln = opLen(B, addr);
    if (addr + ln > blen) break;
    int nxt = addr + ln;
    // Only the 00 ends the ROM's init walk (5900 `LDA $7F2001,X / BEQ ->5915`); the loop ignores every handler's
    // carry (5913 BRA). B1's handler C0/353F is `TYX / INX / CLC`, so inside the walk it is a one-byte step, not a
    // stop. AF / B0 / B2 park in place (C0/3002, C0/3543 TYX / CLC; AF's INX after 3002 only for a non-PC).
    if (op == FOP_RETURN || op == FOP_PC_CONTROLLER_ONCE || op == FOP_PC_CONTROLLER || op == FOP_HALT) {
      if (stopAddr) { *stopAddr = addr; *stopOp = op; }
      break;
    }
    // The bodies step() runs too (vmSharedOp, vmObjEnableOp, vmSpeedOp, and the item / party / tile-copy families):
    // C0/58ED dispatches every op through the event table (5910 JSR / 5913 BRA). An op with no arm here is stepped
    // over by its length (live_vm_op_gaps.md).
    else if (vmSharedOp(mem, B, hdr, addr, obj, &sh)) nxt = sh.ip - hdr;
    else if (op == FOP_REMOVE_OBJECT || op == FOP_PAUSE_OBJECT || op == FOP_RESUME_OBJECT) {
      vmObjEnableOp(mem, actors, nobj, B, hdr, addr, obj, &sh);
    }
    else if (op == FOP_SET_SPEED || op == FOP_SET_SPEED_LOCAL) vmSpeedOp(mem, B, hdr, addr, obj);  // fn0 sets it then RETURNs (scene 13's kids `89 28`)
    else if (op >= FOP_ADD_ITEM_LOCAL && op <= FOP_REMOVE_GOLD &&
        op != FOP_OPEN_MENU) { int ni; CtVmItemFamily(mem->s, B - hdr, addr + hdr, &ni); nxt = ni - hdr; }
    else if (op == FOP_IF_PC_IN_ROSTER || op == FOP_ADD_PC_TO_RESERVE || op == FOP_REMOVE_PC_FROM_ROSTER ||
        op == FOP_ADD_PC_TO_PARTY || op == FOP_MOVE_PC_TO_RESERVE || op == FOP_EQUIP_ITEM || op == FOP_DROP_PC_FROM_PARTY ||
        op == FOP_COUNT_ITEM ||
             op == FOP_HEAL_ALL_PCS || op == FOP_HEAL_ALL_PCS_HP || op == FOP_HEAL_ALL_PCS_MP) {
      CtHRet pg; pg.ip = addr + hdr; pg.carry = 1; pg.ok = 0;
      CtVmPartyGateFamily(mem->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, &pg);
      nxt = pg.ip - hdr;
    }
    else if (op == FOP_COPY_TILES) {                     // C0/3D97: the copy on the WRAM map, and the host's copy of it
      if (sc) ctTileCopyQueue(sc, B[addr + 1], B[addr + 2], B[addr + 3], B[addr + 4], B[addr + 5], B[addr + 6], B[addr + 7]);
      CtVmTileCopyE4(mem->s, B - hdr, addr + hdr);
    }
    // The four staging sound ops (fn0 can stage sound, e.g. loc 271's bell). Effect only; `nxt` is opLen's.
    else if (op == FOP_PLAY_SOUND || op == FOP_PLAY_SONG || op == FOP_FADE_MUSIC || op == FOP_SOUND_COMMAND) (void)vmSoundStage(mem, blen, B, hdr, addr, 12);   // init pass: the cost is not consumed here
    // 0x10-0x16 / 0x18 (the jumps and the compare-and-branch ops) are in vmSharedOp above: CtVmJumpCmpFamily.
    // 0x19/0x1C/0x1A (C0/653B / 654E / 6568) are in vmSharedOp above: the result word $7F0A80,X and the case on
    // its low byte.
    else if (op == FOP_IF_PC_IN_PARTY) {                 // party-membership test (C0/38E8 -> C2/8C36 mode 0):
      int pc = B[addr + 1], present = 0;                 // scan the 3 active-party char ids
      for (int k = 0; k < 3; k++) if (r8(mem, (int)WRAM_AT(BR_PARTY_CHAR_ID) + k) == pc) { present = 1; break; }
      if (!present) nxt = addr + 2 + B[addr + 2];        // absent -> jump; present falls through (addr+3)
      CtVmC2Epilogue(mem->s, gRomImg, (int)gRomImgLen);  // C2/834D after the leaf, as step()'s arm runs it
    }
    // The local INC/DEC/SET 0x71-0x77 (C0/6C69..6CF0) through vm_ops_vars.c's CtVmLocalIncFamily, as step() does.
    else if (op == FOP_LOCAL_INC_BYTE || op == FOP_LOCAL_INC_WORD || op == FOP_LOCAL_DEC_BYTE || op == FOP_LOCAL_SET_ONE_BYTE ||
        op == FOP_LOCAL_SET_ONE_WORD || op == FOP_LOCAL_SET_ZERO_BYTE) {
      int ni = addr + hdr; CtVmLocalIncFamily(mem->s, B - hdr, addr + hdr, &ni);
    }
    // The variable grid, 0x50-0x56/0x58/0x59 (C0/68C6..6A11, local words little-endian), through move.c's
    // CtVmVarFamily, the same call step() makes.
    else if ((op >= FOP_LOCAL_SET_WORD && op <= FOP_GLOBAL_SET_BYTE) || op == FOP_GLOBAL_FROM_LOCAL_BYTE ||
        op == FOP_GLOBAL_FROM_LOCAL_WORD) {   // the whole grid (0x57 is a PC loader)
      int ni = addr + hdr;
      CtVmVarFamily(mem->s, B - hdr, addr + hdr, &ni);    // lengths = opLen's; nxt stays
    }
    // The pointer read 0x48/0x49 and the local arithmetic (C0/6792..67C7, C0/6A1F..6C68): the same calls step() makes.
    else if (op == FOP_LOCAL_PEEK_BYTE ||
        op == FOP_LOCAL_PEEK_WORD) { int ni = addr + hdr; CtVmReadPtrFamily(mem->s, B - hdr, addr + hdr, &ni); }
    // ...and the poke family 0x4A-0x4D (C0/67D7..6829).
    else if (op >= FOP_POKE_BYTE &&
        op <= FOP_POKE_LOCAL_WORD) { int ni = addr + hdr; CtVmPokeFamily(mem->s, B - hdr, addr + hdr, &ni); }
    else if (op == FOP_LOCAL_ADD_BYTE || op == FOP_LOCAL_ADD_LOCAL_WORD || op == FOP_LOCAL_SUB_BYTE || op == FOP_LOCAL_SUB_WORD ||
        op == FOP_LOCAL_SUB_LOCAL_BYTE || op == FOP_LOCAL_SET_BIT || op == FOP_LOCAL_CLEAR_BIT ||
             op == FOP_LOCAL_AND_BYTE || op == FOP_LOCAL_OR_BYTE || op == FOP_LOCAL_XOR_BYTE || op == FOP_LOCAL_SHIFT_RIGHT) {
      int ni = addr + hdr;
      CtVmLocalArithFamily(mem->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, &ni);
    }
    // The object loaders 0x57-0x6D / 0x80 (the PCs), 0x81 / 0x82 (the NPCs) and 0x83 (a field enemy): move.c's
    // CtVmLoaderFamily, the graded body, and the C fields from its stores (vmLoaderOp). The lead PC's placement is the
    // host's here (sc NULL).
    else if (pcSprite(op) >= 0 || (op >= FOP_LOAD_PC && op <= FOP_LOAD_ENEMY)) vmLoaderOp(NULL, mem, a, B, hdr, addr, obj);
    else if (op == FOP_PLACE_AT_TILE || op == FOP_PLACE_AT_TILE_LOCAL || op == FOP_PLACE_AT_POS) vmPlaceOp(mem, a, B, hdr, addr, obj);   // C0/4B74 / 4BC3 / 4C27 (see vmPlaceOp)
    else if (op == FOP_FACE_UP || op == FOP_FACE_DOWN || op == FOP_FACE_LEFT || op == FOP_FACE_RIGHT || op == FOP_SET_FACING ||
        op == FOP_SET_FACING_LOCAL ||   // C0/5535..5593 ->
             op == FOP_OBJECT_FACE_UP || op == FOP_OBJECT_FACE_DOWN || op == FOP_OBJECT_FACE_LEFT || op == FOP_OBJECT_FACE_RIGHT) {  //   the 554B tail
      int ni, tg; CtVmFacingFamily(mem->s, B - hdr, addr + hdr, obj * 2, &ni, &tg);   // $1600 + STZ $1601 (move.c)
      if (tg / 2 < nobj) actors[tg / 2].facing = mem->s[FV_OBJ_FACING + tg] & 3; }          // the C mirror the renderer reads
    else if (op == FOP_SET_SPRITE_PRIORITY) vmPlaceOp(mem, a, B, hdr, addr, obj);  // C0/4C74: $0F80 + the $0C00/$0C01 halves
    // Op 0x84, C0/4867: `INY / TYX / LDA $7F2001,X / LDX $6D / STA $1B01,X`, the whole operand byte into the
    // solidity byte the object-solid scan reads (C0/5BDB). Nearly every `84` lives in fn0.
    else if (op == FOP_SET_SOLID || op == FOP_SET_SCRIPT_PERIOD || op == FOP_REFUSE_CALLS || op == FOP_ACCEPT_CALLS) vmObjByteOp(mem, a, B, hdr, addr, obj);   // C0/4867 / 4876 / 6240 / 624B (see vmObjByteOp)
    // Op 0x0D writes the byte too: nearly every `0D` lives in fn0, and C0/5BA0 reads $1C80.
    else if (op == FOP_SET_COLLISION_FLAGS || op == FOP_SET_SNAP_FLAGS) vmObjByteOp(mem, a, B, hdr, addr, obj);  // C0/6295 / 62A4 (see vmObjByteOp)
    // 0x21 / 0x22 (GetObjCoords, C0/65AA / 65EB) and 0x2D (C0/66A5) are vm_ops_object.c's CtVmObjQueryFamily / CtVmPadBranchFamily,
    // through vmSharedOp above.
    else if (op == FOP_FACE_OBJ || op == FOP_FACE_PARTY) vmFaceToOp(mem, a, B, hdr, addr, obj);  // face toward object / PC (C0/55A0/5605)
    // Op 0xE3, C0/3C05 `LDA $7F2001,X / STA $1F` (D = $0100): the byte is the op's whole effect, here as in step().
    else if (op == FOP_SET_PLAYER_CONTROL) { vmObjByteOp(mem, a, B, hdr, addr, obj); if (explore) *explore = mem->s[FR_PLAYER_CONTROL] ? 1 : 0; }   // C0/3C05
    else if (op == FOP_FADE_BRIGHTNESS) { CtHRet fh; vmFadeOp(mem, B, hdr, addr, obj, &fh);  // screen fade (C0/3CD0, see vmFadeOp): high
      if (bright) {                                       // nibble = the target, low = the speed; speed 0 = instant
        int tg = (B[addr + 1] >> 4) & 0xF;
        if ((B[addr + 1] & 0x0F) == 0) bright[0] = tg;    // 3CF9 STA $19
        bright[1] = tg;                                   // armed: ticks toward the target (C0/1F24)
      } }
    // Anim ops in fn0 set the object's standing anim (fn0 sets it and returns; the runtime never reaches it).
    else if (op == FOP_ANIM_LOOP || op == FOP_ANIM_ONCE || op == FOP_ANIM_FRAME || op == FOP_ANIM_AUTO || op == FOP_ANIM_LOOP_0 ||
        op == FOP_ANIM_LOOP_1 || op == FOP_ANIM_REPEAT) {
      // The handlers' stores ($1680/$1681/$1601/$1780/$1781/$1301,X, $7F0B01,X) through vm_ops_anim.c's CtVmAnimFamily;
      // the renderer's C fields are derived from those bytes. The init pass ignores the carry (it never parks).
      CtHRet ah; ah.ip = addr; ah.carry = 1; ah.ok = 0;
      CtVmAnimFamily(mem->s, B, addr, obj * 2, &ah);
      ctAnimSyncActor(a, (const uint8_t*)mem, obj * 2);
    }
    else if (op == FOP_SHOW || op == FOP_HIDE || op == FOP_HIDE_SELF_FOR_BATTLE || op == FOP_SHOW_OBJECT ||
        op == FOP_HIDE_OBJECT) vmShowOp(mem, actors, nobj, B, hdr, addr, obj);
    else if (op == FOP_PALETTE_COLOR_EFFECT) {         // C0/4A4E: the shared body (vm_ops_screen.c CtVmColorSlotOp) arms the $0520
      CtHRet cs; cs.ip = nxt; cs.carry = 1; cs.ok = 0; //   record / copies the blob; this runner ignores the carry
      CtVmColorSlotOp(mem->s, B - hdr, addr + hdr, &cs);
      nxt = cs.ip - hdr; }                             // (the ROM's IP is $7F:2001-relative: body offset + header)
    else if (op == FOP_OBJ_COLOR_EFFECT) {             // C0/4892: the shared body (vm_ops_screen.c CtVmColorFx) arms the $0520
      CtHRet cf; cf.ip = nxt; cf.carry = 1; cf.ok = 0; //   record / uploads the blob / restores; this runner ignores the
      CtVmColorFx(mem->s, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, obj * 2, &cf);   // carry (C0/5910 / 5913)
      nxt = cf.ip - hdr;                               // (the ROM's IP is $7F:2001-relative: body offset + header)
      uint8_t c = B[addr + 1]; if (c == 0) a->colorFx = 0; else if (c >= 0x20 && c < 0x60) a->colorFx = 1; }  // + the C mirror
    addr = nxt; ops++;
  }
}

int CtVmResolveActors(const uint8_t* raw, int rawLen, const uint8_t* gmem, CtVmActor* out, int maxActors) {
  if (rawLen < 1) return 0;
  int count = raw[0];
  if (count > maxActors) count = maxActors;
  int header = raw[0] * 32;                          // full header (use raw count for ptrs)
  if (1 + header > rawLen) return 0;
  const uint8_t* body = raw + 1 + header;
  int blen = rawLen - 1 - header;
  Mem mem; memInit(&mem, gmem);
  // No previous location filled the arrival bytes $0100-$0104 here, and the lead's load op takes its facing
  // from $0104 & 3 (C0/42B8). The convention, as for a `--scene N` cold start: facing 1, what the loader tail
  // leaves. A script that sets its own facing after the load still wins.
  setRam8(&mem, MR_FIELD_LEAD_FACING, 1);
  for (int n = 0; n < count; n++) {
    out[n].sprite = -1; out[n].x = 0; out[n].y = 0; out[n].px16 = -1; out[n].py16 = -1; out[n].facing = 1;
    out[n].draw = 0; out[n].dead = 0; out[n].defined = 0; out[n].hasPos = 0; out[n].result = 0;
    out[n].solid = 0; out[n].colorFx = 0; out[n].colorGated = 0;   // solid=1 only on load-sprite (below)
  }
  CtVramSinkFn sink = g_ctVramSink;                  // a probe on its own copy of the memory: its DMAs (op 0x29's
  g_ctVramSink = NULL;                               //   font) must not reach the host's VRAM
  for (int n = 0; n < count; n++) {
    int slot0 = (raw[1 + n * 32] | (raw[1 + n * 32 + 1] << 8)) - header;   // ptr rebased to body
    if (slot0 >= 0 && slot0 < blen)
      runFunc(body, blen, header, n, count, slot0, &mem, out, NULL, NULL, NULL, NULL, NULL);
  }
  g_ctVramSink = sink;
  return count;
}

// ---- Live scene scheduler (engine.py tick / _step / run_tasks / _move_op is the Python reference) ----
// What a pre-empt pushes into the return slot: the ROM's $1180,X (C0/6168 / 6005 / 60CC, the invokes C0/5AC5 / 3154,
// C0/5B41), which for a waiter is the 04/07's own byte: the IP stays on the call while the latch $7F0980,X is set. The
// RETURN then lands on the call and the op decides on the latch (C0/6109): still set -> the poll; cleared (the
// pre-empting function ran a 04/07 of its own) -> a fresh install. call_wait_latch_preempt.md.
int ssPushAddr(const CtSS* s) { return s->addr; }
// Per-frame, transient, outside the struct: the debug savestate writes CtScene raw, so its layout must not move.
uint8_t g_ranB0[64];                   // op 0xB0 / 0xAF dispatched in this frame's pass (C0/3002 ran)
uint8_t g_landedB0[64];                // this frame's visit ended on a B0 it did not dispatch (no conga)
// The followers, as the ROM finds them: the party slots $0199 / $019B (the object * 2; bit 7 = empty), slot 1
// first and slot 2 only when slot 1 is filled (C0/345F / 34E2 for op DA, C0/0355 / 036D for the battle return).
// The object init (C0/426A) and the party ops (D4, C0/394E) keep the bytes in WRAM. Not the move mode: a member
// who has left the party keeps it. Returns the count, the objects in fol[].
int ctPartyFollowers(CtScene* sc, int fol[2]) {
  int s1 = ram8(sc->mem, FV_PARTY_MEMBER2), s2 = ram8(sc->mem, FV_PARTY_MEMBER3), nf = 0;
  if (!(s1 & 0x80) && (s1 >> 1) < sc->nobj) {
    fol[nf++] = s1 >> 1;
    if (!(s2 & 0x80) && (s2 >> 1) < sc->nobj) fol[nf++] = s2 >> 1;
  }
  return nf;
}

// $1001,X, the cadence countdown (`st[].dc` shadows it): the queue build tests and decrements it (C0/59F0-59F6), every
// enqueue arm reloads it from the period $1000,X (C0/5A1F / 5A2B / 5A40), op 0x87 re-arms it (C0/488B) and nine routines
// STZ it. Not closed: the period lives in `moveAnim`, so $1000 is authoritative only on a WRAM-seeded scene.
// frame_wiring.md.
void ctSetDc(CtScene* sc, int obj, int v) {
  sc->st[obj].dc = v;
  setRam8(sc->mem, FV_OBJ_SCHED_COUNTDOWN + (uint32_t)obj * 2, v & 0xFF);
}

// Hand a scripted tile copy to the host (CtScenePollTileCopy): the render's copy of the map (SceneData.l1t..) and
// the field's collision planes, which the port keeps outside WRAM. `flags` = the $0144 mask, plus CT_TC_RENDER for
// the picture only or CT_TC_COLL for the planes only (op 0xE5's two halves land on different frames: the planes at
// C0/1790's AF4E, the tilemaps at the style branch's upload).
void ctTileCopyQueue(CtScene* sc, int sl, int st, int el, int eb, int dl, int dt, int flags) {
  if (sc->tcN >= 16) return;
  int* q = sc->tcQ[sc->tcN++];
  q[0] = sl; q[1] = st; q[2] = el; q[3] = eb; q[4] = dl; q[5] = dt; q[6] = flags; q[7] = 0;
}

int fpPtr(CtScene* sc, int obj, int fn) {
  if (obj < 0 || obj >= sc->nobj || fn < 0 || fn >= 16) return -1;
  return (sc->raw[1 + obj * 32 + fn * 2] | (sc->raw[1 + obj * 32 + fn * 2 + 1] << 8)) - sc->header;
}

// C0/FE00, the ROM's random table (op 0x7F, AE2D): from the container (CT_ASSET_TABLE), else the ROM dump
// Memory and actor effects of the non-control ops, mirroring runFunc; coordinate ops also move the live float
// position. Used by step() for the main-loop body.
static void applyEffect(CtScene* sc, int obj, int addr, uint8_t op) {
  CtVmActor* a = &sc->actors[obj]; const uint8_t* B = sc->body; Mem* m = sc->mem; int ps;
  { dbgFlags(); if (gEnvTrace && obj == gEnvTraceObj)   // CT_VMTRACE: trace one object's ops
      fprintf(stderr, "  [vm obj%d blen=%d rawloc=%d story=%d] @%04X op=%02X (%02X %02X %02X)\n", obj,
              sc->blen, m->s[MR_FIELD_LOCATION] | (m->s[MR_FIELD_LOCATION + 1] << 8), m->g[0], addr, op, B[addr+1], B[addr+2], B[addr+3]); }
  if (op == FOP_SET_SPRITE_PRIORITY) { vmPlaceOp(sc->mem, a, B, sc->header, addr, obj); return; }  // C0/4C74 (see vmPlaceOp)
  if (op == FOP_FADE_BRIGHTNESS) {                       // screen fade (see runFunc and vmFadeOp)
    CtHRet fh; vmFadeOp(m, B, sc->header, addr, obj, &fh);
    int tg = (B[addr + 1] >> 4) & 0xF;
    if ((B[addr + 1] & 0x0F) == 0) sc->bright = tg;      // 3CF9 STA $19
    sc->brightTarget = tg;
    return;
  }
  // Op 0x87, script speed, C0/4876: $D9 = operand + 1 (8-bit), ORed with the pause bit of $1000,X and stored to both
  // $1000,X and $1001,X (4886); the second store (C0/488B) re-arms the countdown the queue build (C0/00C1) already
  // reloaded this frame. IP +2, SEC. frame_wiring.md.
  if (op == FOP_SET_SCRIPT_PERIOD) { vmObjByteOp(m, a, B, sc->header, addr, obj);  // see vmObjByteOp
    if (obj >= 0 && obj < sc->nobj) sc->st[obj].dc = m->s[FV_OBJ_SCHED_PERIOD + obj * 2];   // keep the shadow in step
    return;
  }
  if (op == FOP_SET_SOLID) { vmObjByteOp(m, a, B, sc->header, addr, obj); return; }  // $1B01,X solidity (C0/4867, see vmObjByteOp)
  // 0x21 / 0x22 (GetObjCoords, C0/65AA / C0/65EB: `TAX / LDA $1801,X / STA $D9 / LDA $1881,X / STA $DB`, then the two
  // locals, X first) run vm_ops_object.c's CtVmObjQueryFamily through vmSharedOp: the tile bytes as the pass finds them (last frame's
  // commit; the frame's own step lands later, at C0/A810), for any offset the operand names. field_party_slot_table.md.
  if (op == FOP_FACE_OBJ || op == FOP_FACE_PARTY) {          // face toward object / PC (C0/55A0/5605): one body for
    // 0xA8 (`55A4 LDA $7F2001,X / 55A8 TAX`, the object offset) and 0xA9 (`560E LDA $97,X`, the offset at $0197 + operand),
    // vm_ops_move.c's CtVmFaceToFamily (vmFaceToOp); the frame timer restarts on every visit (55F8 STZ $1601,X).
    vmFaceToOp(m, a, B, sc->header, addr, obj);
    ctAnimSyncActor(&sc->actors[obj], sc->mem->s, obj * 2);
    return;
  }
  // 0x4E / 0x4F / 0x65 / 0x66 (the blob copy, local = immediate, the flag page's bits) are not here: step() and the init
  // pass run vm_ops_vars.c's CtVmWramOpFamily through vmSharedOp (F11). 0x48/0x49 (C0/6792/67C7) and 0x4A-0x4D (C0/67D7..6829)
  // are not here either: step() hands them to vm_ops_vars.c's CtVmReadPtrFamily / CtVmPokeFamily.
  // Ops 0x89/0x8A set $1A00 (the fair race's speeds come from these, driven by op 0x7F's random draws).
  if (op == FOP_SET_SPEED || op == FOP_SET_SPEED_LOCAL) vmSpeedOp(m, B, sc->header, addr, obj);  // C0/4B49 / 4B58
  // The local INC/DEC/SET 0x71-0x77 (C0/6C69..6CF0), 8- and 16-bit: vm_ops_vars.c's CtVmLocalIncFamily.
  else if (op == FOP_LOCAL_INC_BYTE || op == FOP_LOCAL_INC_WORD || op == FOP_LOCAL_DEC_BYTE || op == FOP_LOCAL_SET_ONE_BYTE ||
      op == FOP_LOCAL_SET_ONE_WORD || op == FOP_LOCAL_SET_ZERO_BYTE) {
    int ni; CtVmLocalIncFamily(m->s, B - sc->header, addr + sc->header, &ni);
  }
  else if (op == FOP_SET_STORY) { CtHRet h5; CtVmStageFamily(m->s, gRomImg, (int)gRomImgLen, B - sc->header, addr + sc->header, obj * 2, &h5); }   // C0/6A12
  // The variable grid 0x50-0x59 and the local arithmetic 0x5B-0x6F (C0/6A1F..6C68, the rubber-band's 0x6F shift
  // included) are not here: step() hands them to vm_ops_vars.c's CtVmVarFamily / CtVmLocalArithFamily.
  // C0/6299 `LDA $7F2001,X / LDX $6D / STA $1C80,X` and C0/62AE `STA $1C81,X`: the whole operand byte, the storage
  // C0/5BA0, C0/ADA1 and the movers' arrivals read.
  else if (op == FOP_SET_COLLISION_FLAGS || op == FOP_SET_SNAP_FLAGS) vmObjByteOp(m, a, B, sc->header, addr, obj);
  // The object loaders (0x57-0x6D / 0x80 the PCs, 0x81 / 0x82 the NPCs, 0x83 a field enemy): vm_ops_object.c's CtVmLoaderFamily,
  // the graded body; vmLoaderOp mirrors the C fields from its stores.
  else if (pcSprite(op) >= 0 || (op >= FOP_LOAD_PC && op <= FOP_LOAD_ENEMY)) vmLoaderOp(sc, m, a, B, sc->header, addr, obj);
  // The ROM stores X at the tile centre ($1800 low = 0x80, e.g. tile 26 -> 0x1A80 = 424.0) and Y at the foot
  // ($1880 low = 0xFF = anchor - 1/16); op 0x8D (C0/4C27) stores the script's raw words, with no foot anchor (a -1/16
  // there would cross a tile boundary on a tile-aligned word, which the C0/A947 camera-window test reads).
  else if (op == FOP_PLACE_AT_TILE || op == FOP_PLACE_AT_TILE_LOCAL ||
      op == FOP_PLACE_AT_POS) { vmPlaceOp(m, a, B, sc->header, addr, obj);   // see vmPlaceOp
    if (obj == sc->playerObj) { g_leadPlaceSeq++; if (g_leadHeld == obj + 1) g_leadHeld = 0; } }
  else if (op == FOP_FACE_UP || op == FOP_FACE_DOWN || op == FOP_FACE_LEFT || op == FOP_FACE_RIGHT || op == FOP_SET_FACING ||
      op == FOP_SET_FACING_LOCAL ||   // C0/5535..5593 -> the
           op == FOP_OBJECT_FACE_UP || op == FOP_OBJECT_FACE_DOWN || op == FOP_OBJECT_FACE_LEFT || op == FOP_OBJECT_FACE_RIGHT) {  //   554B tail (move.c)
    int ni, tg; CtVmFacingFamily(m->s, B - sc->header, addr + sc->header, obj * 2, &ni, &tg);
    if (tg / 2 < sc->nobj) sc->actors[tg / 2].facing = m->s[FV_OBJ_FACING + tg] & 3; }
  // SHOW / HIDE / REMOVE share one tail, C0/4CD9, which writes $1A81,X: op 0x90 C0/4CD5 #01, op 0x91 C0/4CE0 #00, op 0x7E
  // C0/4CE6 #80, and the cross-object 0x7C (C0/4CEC, #01) / 0x7D (C0/4CF9, #00) on the operand's object. The activation
  // pass tests it (C0/A894: hidden or removed -> not activated). vm_ops_object.c's CtVmShowFamily, the graded body (vmShowOp).
  else if (op == FOP_SHOW || op == FOP_HIDE || op == FOP_HIDE_SELF_FOR_BATTLE || op == FOP_SHOW_OBJECT || op == FOP_HIDE_OBJECT)
    vmShowOp(sc->mem, sc->actors, sc->nobj, B, sc->header, addr, obj);
  // Op 0x88, colour effect (C0/4892): cmd 0x20-0x5F allocates the per-object effect slot (sets $7F0B80,X),
  // cmd 0 closes it. The blob form (0x80-0x8F) only copies palette data; it does not set the ref.
  else if (op == FOP_OBJ_COLOR_EFFECT) {
    uint8_t c = B[addr + 1];
    if (c == 0) {                 // close (C0/48C0): clear the slot ref + restore the palette.
      a->colorFx = 0;
      sc->palRot[obj].active = 0; sc->palBlob[obj].n = 0;   // every object stops cycling now (C0/48C0 has
                                  // no exception)
      // The WRAM side of the close is the shared body's (vm_ops_screen.c CtVmColorFx): C0/48C0 frees the record the ref
      // names and re-uploads the object's 24-byte $E4 record (colours 1-12) into both CGRAM pages, colours 13-15
      // untouched, only when the ref $7F0B80,X is not negative (48C8 BMI).
    }
    else if (c >= 0x80 && c < 0x90) {                              // blob (C0/49F8-4A43): inline palette colours.
      // The blob is a CGRAM-shadow write per palette slot (C0/49F8): $DB = 0x80 + ($0F81,X >> 1) * 16, $DD = 2 * ($DB |
      // (cmd & 0x0F)), and two MVNs copy the script's bytes to $7E:2200+$DD (4A25-4A34) and $7E:2000+$DD (4A35-4A43). The
      // MVNs are the shared body's (vm_ops_screen.c CtVmColorFx); this arm keeps the C mirror. field_op88_objslot.md.
      int start = c & 0x0F, len = B[addr + 2] | (B[addr + 3] << 8), nbytes = len - 2;
      if (nbytes < 0) nbytes = 0;
      int ncol = nbytes / 2;                                        // the C mirror the swirl's clip/retention path reads
      if (start + ncol > 16) ncol = 16 - start;
      sc->palBlob[obj].start = start; sc->palBlob[obj].n = ncol;
      for (int i = 0; i < ncol; i++) sc->palBlob[obj].bgr[i] = B[addr + 4 + i * 2] | (B[addr + 4 + i * 2 + 1] << 8);
    }
    else if (c >= 0x20 && c < 0x60) {                              // ref/SET: arm the slot
      a->colorFx = 1;
      // C0/4892: cmd 0x20/0x30 BEQ ->C0/4919 (the rotate arm); cmd&0xF0 == 0x40 BRL ->C0/4970 (a colour ramp,
      // not ported in this C mirror). The arm at 4919 allocates the slot for any object, PC or NPC. p1 = B[addr+2]
      // packs start (p1>>4) and span (p1&0x0F); p2 = B[addr+3] = rate (frames per step). Start is the colour index
      // within the sprite's 16-colour palette. The per-frame processor FD/E532 rotates span+1 colours left.
      if (c == 0x20 || c == 0x30) {
        uint8_t p1 = B[addr + 2], p2 = B[addr + 3];
        sc->palRot[obj].start = (p1 >> 4); sc->palRot[obj].span = (p1 & 0x0F);
        sc->palRot[obj].rate = p2 ? p2 : 1; sc->palRot[obj].ctr = 0; sc->palRot[obj].phase = 0;
        sc->palRot[obj].active = (p1 & 0x0F) > 1;
      }
    }
  }
}
void reqOp(CtScene* sc, int target, int function, int priority) {
  if (target >= sc->nobj || function >= 16 || priority >= 8) return;
  // C0/5FC8-5FD0: refuse if $1100 bit7 (inactive) or $1000 bit7 (cadence paused).
  if (ram8(sc->mem, FV_OBJ_CALL_BUSY + (uint32_t)target * 2)) return;   // C0/5FC3 `LDA $1C01,X / BNE ->6039` (op 0x08's wait)
  if (vmMode(sc, target) & 0x80) return;
  if (sc->actors[target].cadPause) return;
  CtSS* ts = &sc->st[target];
  if (ts->prio == priority) return;
  // Defer: target busy at a higher priority (lower number) -> stash the REQ at its priority slot, so the RETURN
  // scan (op 0x00, p > prio) resumes it once the higher function finishes. The guard is on the slot being
  // written (ret[priority]); ret[ts->prio] holds the function ts->prio pre-empted.
  if (ts->addr >= 0 && ts->prio < priority) { if (ts->ret[priority] == 0) ts->ret[priority] = fpPtr(sc, target, function); return; }
  if (ts->addr >= 0) ts->ret[ts->prio] = ssPushAddr(ts);          // C0/6005 / 60CC / 6168: $1180 (a waiter's 04 byte)
  ts->addr = fpPtr(sc, target, function); ts->prio = priority;
  { uint32_t ipw = (uint32_t)(ts->addr + sc->header);             // C0/6027 / 60F0 / 618C STA $1180,X, in WRAM now:
    setRam8(sc->mem, FV_OBJ_IP + (uint32_t)target * 2, ipw & 0xFF);   //   the callee's own visit (up to a cadence period
    setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)target * 2, (ipw >> 8) & 0xFF); }   // later) is not what commits it
  // A pre-empting function drops the target's in-flight move. All three install arms end with the same four
  // stores, in this order: `STA $1180,X / STA $1C00,X / STZ $1A80,X / STZ $1A01,X` (op 0x02 C0/6027-6034, op 0x03
  // C0/60F0-60FD, op 0x04 C0/618C-6199; ops 0x05/0x06/0x07 BRL into the same bodies). Only the pre-empt arm reaches
  // them, so this sits after the early returns.
  vmTicketStop(sc, target);                                        // C0/6031+6034 / 60FA+60FD / 6196+6199
  // ts->dc is not reset: the ROM's REQ/CALL leaves $1001 alone, so the callee runs on the existing cadence phase.
}
// Op 0xFF's host parts (CtVmScreenModeFamily). < $90 (C0/3FBB-3FFC): the fade loop's first pass runs here (`DEC $19`
// while it is positive), then the sequence (< $80, `JML $C3:0000`, sequence_table.md) or the bank-$FD warp
// (gate_warp_fd_family.md) is requested; the host runs the rest. The visit parks on the op.
static void vmFfLeave(void* ctx, int sub) {
  CtScene* sc = (CtScene*)ctx;
  if (!sc->seqHas && !sc->warpReq) {
    uint8_t b19 = ram8(sc->mem, FR_INIDISP_SHADOW);
    sc->ffFade = (b19 != 0 && !(b19 & 0x80));                // 3FBB LDA $19 / BEQ / BMI
    if (sc->ffFade) { setRam8(sc->mem, FR_INIDISP_SHADOW, (uint8_t)(b19 - 1)); CtSceneSyncBright(sc); gFfFadeBegan = 1; }   // 3FC1 DEC $19
  }
  if (sub < 0x80) { sc->seqReq = sub; sc->seqHas = 1; }
  else sc->warpReq = sub;
}
// 96, C0/4181: `LDA $4210 / BPL` (the vblank-flag spin, NMI on), `JSR C0/0B4E`, `LDX #06FF / TXS`, `JML FD/C000`: a cold
// reboot that never returns to the runner. The host performs the spin and the cold init at the vblank, as for 0xDF/0xE1
// (the host). oracle_rdnmi_rule.md.
static void vmFfReboot(void* ctx) { ((CtScene*)ctx)->rebootReq = 3; }
// 9F's C2/8D65 `STA $30:7FE2`: the battery's, not on the look-ahead's copy.
static void vmFfSram(void* ctx, int off, int v) { (void)ctx; if (!gAheadSpec && g_ctSramSink) g_ctSramSink(off, v); }
// The scheduler ops 00 / 02-07 run vm_ops_flow.c's CtVmSchedFamily on WRAM. This runner keeps its scheduler in C (CtSS: the IP,
// the level, the saved IPs), so around the body it publishes an object's level ($1C00,X), its saved IPs (the $7F0580
// rows) and its IP ($1180,X), and reads them back. The caller's wait latch $7F0980,X is WRAM's alone. An object this
// runner holds idle (addr < 0) is the ROM's object parked on an op 00 at level 7: its $1180 keeps that 00.
static void vmSchedPublish(CtScene* sc, int o) {
  uint8_t* r = sc->mem->s; const CtSS* t = &sc->st[o]; int X = o * 2, hdr = sc->header;
  r[FV_OBJ_LEVEL + X] = (uint8_t)t->prio;
  for (int p = 0; p < 8; p++) {
    int v = t->ret[p] ? (t->ret[p] + hdr) & 0xFFFF : 0;
    r[FV_CALL_SAVE + p * 0x80 + X] = (uint8_t)v; r[FV_CALL_SAVE + 1 + p * 0x80 + X] = (uint8_t)(v >> 8);
  }
  if (t->addr >= 0) { int v = (t->addr + hdr) & 0xFFFF; r[FV_OBJ_IP + X] = (uint8_t)v; r[FV_OBJ_IP + 1 + X] = (uint8_t)(v >> 8); }
}
static void vmSchedRead(CtScene* sc, int o) {
  const uint8_t* r = sc->mem->s; CtSS* t = &sc->st[o]; int X = o * 2, hdr = sc->header;
  t->prio = r[FV_OBJ_LEVEL + X];
  for (int p = 0; p < 8; p++) {
    int v = r[FV_CALL_SAVE + p * 0x80 + X] | (r[FV_CALL_SAVE + 1 + p * 0x80 + X] << 8);
    t->ret[p] = v ? v - hdr : 0;
  }
}
static int vmSchedOp(CtScene* sc, CtSS* s, const uint8_t* B, int addr, int obj) {
  uint8_t* r = sc->mem->s; int hdr = sc->header, X = obj * 2; uint8_t op = B[addr];
  CtHRet h;
  if (op == FOP_RETURN) {
    // A function this runner started on an idle object saved no IP for it (the ROM saves the 00 that object parks on,
    // at level 7): the scan's level-7 slot is then this 00, which parks the same way.
    int any = 0;
    for (int p = s->prio + 1; p < 8; p++) if (s->ret[p]) { any = 1; break; }
    if (s->prio < 7 && !any) s->ret[7] = addr;
    vmSchedPublish(sc, obj);
    CtVmSchedFamily(r, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, X, &h);
    vmSchedRead(sc, obj);
    if (!h.carry) {                                 // level 7: the object is done (5FB3 TYX / CLC)
      int v = (addr + hdr) & 0xFFFF; r[FV_OBJ_IP + X] = (uint8_t)v; r[FV_OBJ_IP + 1 + X] = (uint8_t)(v >> 8);
      s->addr = -1; sc->hasTask[obj] = 0;           // the port's own: an idle object shows no walk (its $1A01 stands)
      return 1;
    }
    s->addr = h.ip - hdr;
    return 0;                                       // 5FB1 SEC: the runner keeps going
  }
  int arg = B[addr + 1], tx = (op >= FOP_CALL_PARTY) ? ctVmPartySlotTarget(r, arg) : arg;  // 61F2 / 6207 / 6225 LDA $97,X
  if (op >= FOP_CALL_PARTY) (void)vmSlotTarget(sc->mem, op, arg);                  // (CT_SLOTTRACE's line)
  int t = (!(tx & 0x81) && tx / 2 < sc->nobj) ? tx / 2 : -1;
  int p0 = -1;
  if (t >= 0) { vmSchedPublish(sc, t); p0 = r[FV_OBJ_LEVEL + tx]; }
  CtVmSchedFamily(r, gRomImg, (int)gRomImgLen, B - hdr, addr + hdr, X, &h);
  if (t >= 0) {
    vmSchedRead(sc, t);
    if (r[FV_OBJ_LEVEL + tx] != p0) {                     // an install arm ran (6027-6034 / 60F0-60FD / 618C-6199): the
      CtSS* ts = &sc->st[t];                        //   target's IP is the function, its mover dropped
      ts->addr = (r[FV_OBJ_IP + tx] | (r[FV_OBJ_IP + 1 + tx] << 8)) - hdr;
      vmTicketStop(sc, t);
    }
  }
  s->addr = h.ip - hdr;
  return h.carry ? 0 : 1;
}
int step(CtScene* sc, int obj) {            // 1 = yield, 0 = continue
  CtSS* s = &sc->st[obj]; const uint8_t* B = sc->body; int blen = sc->blen, addr = s->addr;
  // Op 0xFF < $90 has left the main loop for good (C0/3FC1's fade loop, then C0/3FD3 `JSR C0/0B4E / LDX #06FF / TXS` and
  // the JML): its loop is inside the runner's visit, so no object is visited again -- not the ones behind it in that
  // frame's queue, not anyone on a later frame. (Leg 72, the Gate out of loc 024: the port ran obj12's `E8 53` 48 frames
  // into the tunnel; the cartridge posts nothing after the op's `10 37`.)
  if (sc->seqHas || sc->warpReq) return 1;
  if (addr < 0 || addr >= blen) { s->addr = -1; return 1; }
  uint8_t op = B[addr]; int ln = opLen(B, addr);
  if (obj >= 0 && obj < 64) sc->atB0[obj] = (op == FOP_PC_CONTROLLER || op == FOP_PC_CONTROLLER_ONCE);  // both run C0/3002 (0xAF: C0/2FFD)
  if (obj >= 0 && obj < 64 && (op == FOP_PC_CONTROLLER || op == FOP_PC_CONTROLLER_ONCE)) g_ranB0[obj] = 1;
  { dbgFlags(); if (gEnvTraceAll && (obj == gEnvTraceAllObj || gEnvTraceAllObj < 0))   // CT_VMTRACE_ALL: every op; <0 = all objs
      fprintf(stderr, "  [run obj%d] t%d @%04X op=%02X p%d\n", obj, gVmTick, addr, op, s->prio); }
  if (gEnvTrace &&
      (op == FOP_SET_PLAYER_CONTROL || (op >= FOP_CALL && op <= FOP_CALL_PARTY_WAIT_END) || op == FOP_WALK_TO_TILE ||
          op == FOP_MOVE_TO_TILE ||
       op == FOP_COPY_TILES || op == FOP_COPY_TILES_REDRAW || op == FOP_SET_SPRITE_PRIORITY || op == FOP_SHOW_OBJECT ||
           op == FOP_HIDE_OBJECT ||
       op == FOP_SHOW || op == FOP_HIDE ||
       ((op == FOP_ANIM_LOOP || op == FOP_ANIM_ONCE || op == FOP_ANIM_REPEAT || op == FOP_ANIM_FRAME) && obj == 1))) {
    fprintf(stderr, "[vm f%d] obj%d %04X:", gVmTick, obj, addr);
    for (int k = 0; k < ln && k < 8; k++) fprintf(stderr, " %02X", B[addr + k]);
    fprintf(stderr, "\n");
  }
  if (addr + ln > blen) { s->addr = -1; return 1; }
  int nxt = addr + ln;
  if (op == FOP_RETURN) {
    // C0/5F74, the return: vm_ops_flow.c's CtVmSchedFamily (vmSchedOp). Level 7 parks on the op (5F7B BEQ ->5FB3 TYX / CLC);
    // below it the level's saved slot is cleared and $1C00,X climbs to the first non-zero slot, whose IP the runner
    // goes on at in this visit (5FB1 SEC, 5AB6 DEC $67). vm_return_visit.md.
    return vmSchedOp(sc, s, B, addr, obj);
  }
  if (op == FOP_PC_CONTROLLER || op == FOP_PC_CONTROLLER_ONCE) {  // the PC controller, C0/3002 (0xAF: C0/2FFD): vm_runner.c's CtVmPlayerCtlFamily
    // The body makes the $0138 early-out, the 3009 STY $C7 spill, the $1A01,X arm and the followers' C0/A26B / A2CE; the
    // lead's arm (3040-3054) is this runner's own, because the host steps the lead (CtPlayerControl, C0/881E) and its
    // timing against this pass is the host's. (A staged op 0xE0 commits in the $0119 fade drain in CtSceneTick; the
    // object parks on the E0.) field_touch_preempt.md, party_follower_ring.md.
    VmPcCtlCtx cx = { sc, obj };
    CtVmPlayerCtlHooks hk = { vmPcCtlLead, vmPcCtlFollower, &cx };
    CtHRet h;
    CtVmPlayerCtlFamily(sc->mem->s, gRomImg, (int)gRomImgLen, B - sc->header, addr + sc->header, obj * 2, &hk, &h);
    if (op == FOP_PC_CONTROLLER_ONCE) s->addr = nxt;         // C0/2FFD's INX
    return 1;
  }
  // Ops 0xB1 / 0xB2 (C0/353F / 3543, the plain yields: step over / park, CLC) are in vmSharedOp below: CtVmYieldFamily.
  // The shared bodies with no C mirror (vmSharedOp above): their IP and their carry, as the ROM's handler leaves them.
  { CtHRet sh; uint8_t o117 = sc->mem->s[FR_TRANSFER_REQ];
    if (vmSharedOp(sc->mem, B, sc->header, addr, obj, &sh)) {
      // Op 0xE7, scroll-to (C0/3E30, vm_ops_screen.c's CtVmScrollFamily): its arm's STZ $1F (3E57) turns player control off for
      // the whole pan; the C copy follows the byte. The camera then seeks $1D0A/$1D0E toward $1D02/$1D03 while the op
      // parks on $1D00 (CtSceneCameraSeekTick, C0/91AC; battle_entry_camera.md A.2).
      // Op 0xD8 (the battle request, C0/3A83, vm_ops_exit.c's CtVmBattleReqFamily) issues with STZ $1F (3AA8) the same way: the
      // request's consumer is the field tick (the host, C0/1770-18D6); without one (ct.exe --vmdiff) the op parks forever.
      if (op == FOP_SCROLL_TO) sc->explore = sc->mem->s[FR_PLAYER_CONTROL] ? 1 : 0;
      if (op == FOP_START_BATTLE && !(o117 & 0x01) && (sc->mem->s[FR_TRANSFER_REQ] & 0x01)) sc->explore = 0;  // only the issuing visit
      // Ops 0xDD / 0xDE (C0/3B1B / 3B45, vm_ops_exit.c's CtVmChangeLocNow) changed $0100 here (the oracle's `--monitor 7E0100:2`
      // shows it on this op's frame), so CT_LOCTRACE prints here as CtScenePollLocChange prints a commit's; style = $1E.
      if (op == FOP_SET_LOCATION || op == FOP_SET_LOCATION_NO_RAMP) {
        static int t = -1; if (t < 0) t = getenv("CT_LOCTRACE") ? 1 : 0;
        if (t) printf("loctrace: -> loc %03X tile(%d,%d) facing=%d style=%d\n", (B[addr + 1] | (B[addr + 2] << 8)) & 0x1FF,
                      B[addr + 3], B[addr + 4], (B[addr + 2] >> 1) & 3, op == FOP_SET_LOCATION_NO_RAMP ? 1 : 0);
      }
      // Op 0xB8 (C0/3557, vm_ops_screen.c's CtVmStageFamily) stages the string table at $012B/$012C/$012D; sc->tbTable is the
      // host's file-address view of the same bytes. Op 0xBB's precondition is C0/3570 `LDA $2D / BNE`.
      if (op == FOP_SET_STRING_TABLE) sc->tbTable = (B[addr + 1] | (B[addr + 2] << 8) | (B[addr + 3] << 16)) - 0xC00000;
      s->addr = sh.ip - sc->header; return sh.carry ? 0 : 1; }
    if (op == FOP_REMOVE_OBJECT || op == FOP_PAUSE_OBJECT || op == FOP_RESUME_OBJECT) {
      vmObjEnableOp(sc->mem, sc->actors, sc->nobj, B, sc->header, addr, obj, &sh);
      s->addr = sh.ip - sc->header; return sh.carry ? 0 : 1;
    } }

  // ---- The six sound ops (disasm/notes/audio_commands.md sec. 6) ----
  // The complete set (every `JSL $C7:0004` and $2140-$2143 access in bank $C0): $E8/$EA/$EB/$EC stage the 4-byte
  // mailbox at $1E00-$1E03 and JSL the sound service; $ED/$EE poll an APU port. All six end `CLC`: they yield the
  // visit, like $AF/$B1.
  if (op == FOP_PLAY_SOUND || (op >= FOP_PLAY_SONG && op <= FOP_WAIT_SONG_END && op != FOP_INVALID_E9)) {
    switch (op) {
      case FOP_PLAY_SOUND: case FOP_PLAY_SONG: case FOP_FADE_MUSIC: case FOP_SOUND_COMMAND:  // the four staging ops -> the shared implementation
        { int rr = vmSoundStage(sc->mem, sc->blen, B, sc->header, addr, sc->rasterLine);   //   (also reached from the init pass, runFunc)
          // The synchronous upload (song_load_freeze.md sec. 6): the JSL returned after `rr>>10` frame boundaries,
          // on raster line `rr & 1023`. The runner loop (CtSceneTick pass 2) reads these after this visit.
          if (rr >= 0) { sc->sndPosted = 1; sc->sndFreezeFrames += rr >> 10; sc->rasterLine = rr & 1023; sc->sndOpAddr = addr; } }
        break;
      case FOP_WAIT_MUSIC_FADE: case FOP_WAIT_SONG_END: {  // C0/3CBC / 3CC5: the port polls, vm_ops_sound.c's CtVmApuPollFamily
        CtHRet ph; CtVmApuPollFamily(B - sc->header, addr + sc->header, vmSoundPortHook, NULL, &ph);
        s->addr = ph.ip - sc->header; return 1;   // a busy port parks: the op re-executes next visit
      }
    }
    s->addr = nxt; return 1;
  }
  // The pad branches 0x30/0x31/0x34-0x39/0x3B/0x3C/0x3F-0x44 (C0/66B2..6782) and 0x47 (C0/6788) run move.c's
  // CtVmPadBranchFamily through vmSharedOp above, on the held pair $00F2, the dash byte $00F8 and the edge latches $0150 /
  // $0151 (C0/0097). Not taken = jump by the operand from its own address (66D0). field_tick.md.
  // Ops 0x08 / 0x09, C0/6240 `LDX $6D / LDA #01 / STA $1C01,X / TYX / INX / SEC / RTS` and C0/624B (`LDA #00`,
  // same tail): the only writers of $1C01,X, the invoke prologues' first refusal (5AC7 / 3156 `LDA $1C01,X / BNE`,
  // CtVmInvokeGate).
  if (op == FOP_REFUSE_CALLS ||
      op == FOP_ACCEPT_CALLS) { vmObjByteOp(sc->mem, &sc->actors[obj], sc->body, sc->header, s->addr, obj); s->addr = nxt; return 0; }
  if (op == FOP_TEXTBOX_AUTO || op == FOP_CHOICE_AUTO || op == FOP_TEXTBOX_TOP || op == FOP_TEXTBOX_BOTTOM ||
      op == FOP_CHOICE_TOP || op == FOP_CHOICE_BOTTOM) {
    // C0/357A `LDA $29 / BNE ->35B2` comes before the request: a box already up parks a fresh op too (TYX /
    // CLC / RTS, no request, no latch).
    if (getenv("CT_TBOPDBG")) {
      // A decision op also carries the cursor machine: $0162 (0 none / 1 requested / 2 cursor live /
      // 3 confirmed), $0163 the cursor's line, $0164/$0165 the first/last option line, $0166 the confirmed
      // line the completion arm stores as the script's `result`. Printed only for 0xC0/0xC3/0xC4.
      char dec[96]; dec[0] = 0;
      if (op == FOP_CHOICE_AUTO || op == FOP_CHOICE_TOP || op == FOP_CHOICE_BOTTOM)
        snprintf(dec, sizeof dec, " $0162=%02X $0163=%02X $0164=%02X $0165=%02X $0166=%02X $0215=%02X",
                 ram8(sc->mem, FR_DECISION_STATE), ram8(sc->mem, FR_DECISION_CURSOR_LINE), ram8(sc->mem, FR_DECISION_FIRST_LINE),
                 ram8(sc->mem, FV_DECISION_LAST_LINE), ram8(sc->mem, FV_DECISION_RESULT_LINE), ram8(sc->mem, BR_MSG_ENGINE_ANSWER));
      fprintf(stderr, "[tbop] f%d obj%d @%04X op=%02X str=%d $0129=%02X latch=%02X%s -> %s\n",
              gVmTick, obj, addr, op, B[addr + 1], ram8(sc->mem, MR_FIELD_TEXTBOX_STATE),
              ram8(sc->mem, FV_OBJ_TEXTBOX_LATCH + (uint32_t)obj * 2), dec,
              ram8(sc->mem, MR_FIELD_TEXTBOX_STATE) != 0 ? "PARK (box up)"
              : (ram8(sc->mem, FV_OBJ_TEXTBOX_LATCH + (uint32_t)obj * 2) == 0 ? "REQUEST" : "COMPLETE (advance)")); }
    // The body is vm_ops_screen.c's CtVmTextFamily (C0/3570, C0/35B5, C0/35FC, C0/3643, C0/36AA, C0/36DD), shared with the graded
    // runner. What the body did decides the host's mirror: a request issued ($0129 was clear and the op parked: the only
    // arm that parks with $0129 clear is the issue, which sets it) puts the box's string and the decision's option lines in the C fields the renderer reads; a completion (carry set,
    // the IP advanced) takes them down and copies a decision's result ($7F0A80,X) to op 0x1A's C mirror.
    int X = obj * 2;
    uint8_t box0 = ram8(sc->mem, MR_FIELD_TEXTBOX_STATE);
    CtHRet th; CtVmTextFamily(sc->mem->s, gRomImg, (int)gRomImgLen, B - sc->header, addr + sc->header, X, &th);
    if (!th.ok) return 1;                         // $012D == 0: the ROM's fatal hang C0/2E1E; the object never advances
    if (th.carry) {                               // the completion arm
      if (op == FOP_CHOICE_AUTO || op == FOP_CHOICE_TOP || op == FOP_CHOICE_BOTTOM) {
        if (obj >= 0 && obj < sc->nobj) sc->actors[obj].result = ram8(sc->mem, FV_OBJ_RESULT + (uint32_t)X);
        sc->tbPendChoice = -1;
      }
      sc->textbox = 0; s->tb = 0; s->addr = th.ip - sc->header; return 0;
    }
    if (box0 == 0) {                              // the request arm (C0/3586, C0/3674)
      sc->textbox = 1; sc->tbIndex = B[addr + 1]; sc->tbTableAtShow = sc->tbTable;
      sc->tbChoice = (op == FOP_CHOICE_AUTO || op == FOP_CHOICE_TOP || op == FOP_CHOICE_BOTTOM); sc->tbObj = obj;
      // The decision ops (len 3) carry the option-line config in operand2; the renderer places the cursor from it.
      sc->tbOpt = sc->tbChoice ? B[addr + 2] : -1;
      sc->tbOp = op; s->tb = 1;
    }
    return 1;                                     // parked: a request issued, or the box machine still busy
  }
  if (op == FOP_SCREEN_MODE) {                       // the screen mode, C0/3FAF: vm_ops_screen.c's CtVmScreenModeFamily
    // The body makes 3FB5's $01DF store and every >= $90 sub but 96 (the iris, the wipe's handshake with C3/01E4, the
    // circles, 9E's entry-0C wait, 9F's C2 gate). The host's: < $90 leaves the field engine (vmFfLeave) and 96 reboots
    // (vmFfReboot), both parked on the op; 9F's SRAM store goes to the battery (vmFfSram). C0/400C's CLC ends the visit
    // on every path (the runner's `5AB4 BCC`). field_tick.md, field_window_wipe.md.
    int sub = B[addr + 1];
    static int wt = -1; if (wt < 0) { const char* e = getenv("CT_WIPETRACE"); wt = (e && *e) ? 1 : 0; }   // CT_WIPETRACE
    if (wt && sub >= FOP_SCREEN_MODE_WIPE_OPEN_1 && sub <= FOP_SCREEN_MODE_WIPE_CLOSE_2)
      printf("wipe: t%d op FF %02X $0139=%02X $0350=%02X $0351=%02X $0153=%02X frz=%d ldf=%d\n", gVmTick, sub,
             ram8(sc->mem, FR_WINDOW_FX_STATE), ram8(sc->mem, FV_WIPE_MODE), ram8(sc->mem, FV_WIPE_STEP), ram8(sc->mem, FR_HDMA_BUILD_FLAGS),
             sc->sndFrozenTick, sc->loadFadeIn);
    CtVmScreenModeHooks hk = { vmFfLeave, vmFfReboot, vmFfSram, sc };
    CtHRet h;
    CtVmScreenModeFamily(sc->mem->s, gRomImg, (int)gRomImgLen, B - sc->header, addr + sc->header, obj * 2, &hk, &h);
    if (!h.ok) { s->addr = nxt; return 1; }         // A0 and up (the table's stub $5F6E, then code): not ported, stepped over
    int moved = (h.ip - sc->header) != addr;
    if (sub == FOP_SCREEN_MODE_IRIS_OPEN || sub == FOP_SCREEN_MODE_IRIS_CLOSE) sc->irisState = sub - 0x8F;  // the C mirror of $39 (ctIrisFrame)
    if ((sub == FOP_SCREEN_MODE_WIPE_CLOSE_1 || sub == FOP_SCREEN_MODE_WIPE_CLOSE_2) && moved) sc->bright = 0;  // 40C2 / 4154 STZ $19's C mirror
    if (wt && sub >= FOP_SCREEN_MODE_WIPE_OPEN_1 && sub <= FOP_SCREEN_MODE_WIPE_CLOSE_2 && moved)
      printf("wipe: t%d op FF %02X complete $0119=%02X $0128=%02X\n", gVmTick, sub, ram8(sc->mem, FR_INIDISP_SHADOW), ram8(sc->mem, FR_HDMAEN_SHADOW));
    s->addr = h.ip - sc->header;
    return 1;
  }
  if (op == FOP_ADD_ITEM_LOCAL || op == FOP_IF_HAS_ITEM || op == FOP_ADD_ITEM || op == FOP_REMOVE_ITEM ||
      op == FOP_IF_HAS_GOLD || op == FOP_ADD_GOLD || op == FOP_REMOVE_GOLD) {
    // ---- The $C1 item + gold family: C0/3780 (0xC9), C0/37B1 (0xCA), C0/37C7 (0xC7), C0/37E3 (0xCB), C0/3827 (0xCC),
    // C0/385B (0xCD), C0/3874 (0xCE). All seven put the operand in Y and a leaf index in A and `JSL $C1:8003`: move.c's
    // ctVmC1Gate. Carry is set on every exit. The IP is the ROM's, counted from $7F:2001 (`STX $C7`).
    // field_item_gold_family.md.
    int ni = addr + sc->header;
    CtVmItemFamily(sc->mem->s, B - sc->header, addr + sc->header, &ni);
    g_ctVmItemOps++;              // liveness counter for CT_BAGDUMP
    s->addr = ni - sc->header; return 0;
  }
  if (op >= FOP_POKE_BYTE && op <= FOP_POKE_LOCAL_WORD) {
    // ---- The poke family: C0/67D7 (0x4A byte), C0/67FB (0x4B word), C0/680C (0x4C local byte), C0/6829 (0x4D
    // local word), all through the 24-bit pointer C0/67E3 stages at $01D0-$01D2; vm_ops_vars.c's CtVmPokeFamily. SEC on
    // every exit. The IP is the ROM's, as for 0x88 below: 0x4C/0x4D spill it into $01D9 (`6813 STX $D9`), counted
    // from $7F:2001, pointer table included.
    int ni = addr + sc->header;
    CtVmPokeFamily(sc->mem->s, B - sc->header, addr + sc->header, &ni);
    s->addr = ni - sc->header; return 0;
  }
  if (op == FOP_LEAP_TO_TILE) {
    // ---- Op 0x7A, C0/4D06: the jump toward a tile; vm_ops_move.c's CtVmOp7A, all three arms on $1A80,X / $1A01,X (armed and
    // running -> park; armed and spent -> ip + 4, SEC; not armed -> the arm and park). The motion is C0/AAC7's.
    // field_quad_window.md.
    int X = obj * 2, busy = sc->mem->s[FV_OBJ_STEP_TICKET + X];
    CtHRet h;
    CtVmOp7A(sc->mem->s, gRomImg, B - sc->header, addr + sc->header, X, &h);   // (4D7C / 4DCF / 4DF6 the ticket)
    if (!busy) { sc->hasTask[obj] = !h.carry; sc->vecMove[obj] = 0; }
    s->addr = h.ip - sc->header;
    return !h.carry;
  }
  if (op == FOP_FADE_COLOR_MATH || op == FOP_QUAD_WINDOW) {
    // ---- The screen-effect ops: C0/3D07 (0xF1: COLDATA $0121/$0122, CGADSUB $0BE0, the $0118 request) and C0/3F26
    // (0xFE: the eight 8.8 channels $7F:1CE9.., their deltas through the divider, the countdown $7F:1CE8, $0139 = 6);
    // vm_ops_screen.c's CtVmScreenFxOp. 0xFE exits CLC (3FAD); 0xF1 SEC on its two-operand arms, CLC on the transition arms
    // (3D41).
    CtHRet h;
    CtVmScreenFxOp(sc->mem->s, B - sc->header, addr + sc->header, &h);
    s->addr = h.ip - sc->header; return h.carry ? 0 : 1;
  }
  // ---- op 0x47 (C0/6788): `INY / TYX / LDA $7F2001,X / STA $6B / BRA 6784` (INY / TYX / SEC / RTS) -- the anim drain's
  // raster deadline ($016B, the byte C0/CA99 compares the V counter with) from the operand; two bytes, the visit goes on.
  if (op == FOP_LOCAL_PEEK_BYTE || op == FOP_LOCAL_PEEK_WORD || op == FOP_LOCAL_ADD_BYTE || op == FOP_LOCAL_ADD_LOCAL_WORD ||
      op == FOP_LOCAL_SUB_BYTE || op == FOP_LOCAL_SUB_WORD || op == FOP_LOCAL_SUB_LOCAL_BYTE ||
      op == FOP_LOCAL_SET_BIT || op == FOP_LOCAL_CLEAR_BIT || op == FOP_LOCAL_AND_BYTE || op == FOP_LOCAL_OR_BYTE ||
          op == FOP_LOCAL_XOR_BYTE || op == FOP_LOCAL_SHIFT_RIGHT) {
    // ---- The pointer read (C0/6792 / 67C7) and the local arithmetic (C0/6A1F..6C68): vm_ops_vars.c's CtVmReadPtrFamily /
    // CtVmLocalArithFamily (0x63/0x64 use the $FF20/$FF28 tables; 0x6F is a do-while on $01D9). All SEC. IP from
    // $7F:2001, as for the grid.
    int ni = addr + sc->header;
    if (op == FOP_LOCAL_PEEK_BYTE ||
        op == FOP_LOCAL_PEEK_WORD) CtVmReadPtrFamily(sc->mem->s, B - sc->header, addr + sc->header, &ni);
    else CtVmLocalArithFamily(sc->mem->s, gRomImg, (int)gRomImgLen, B - sc->header, addr + sc->header, &ni);
    s->addr = ni - sc->header; return 0;
  }
  if ((op >= FOP_LOCAL_SET_WORD && op <= FOP_GLOBAL_SET_BYTE) || op == FOP_GLOBAL_FROM_LOCAL_BYTE ||
      op == FOP_GLOBAL_FROM_LOCAL_WORD) {
    // ---- The variable-assignment grid: C0/68C6 (0x50 imm word->local), 68E9/6913 (0x51/0x52 local->local),
    // 693D/6964 (0x53/0x54 global->local), 698B (0x55 storyline->local), 69A6 (0x56 imm->global), 69C4/69EB
    // (0x58/0x59 local->global), 8 and 16 bits; vm_ops_vars.c's CtVmVarFamily (it also spills $01D9 as the ROM does).
    int ni = addr + sc->header;
    CtVmVarFamily(sc->mem->s, B - sc->header, addr + sc->header, &ni);
    s->addr = ni - sc->header; return 0;
  }
  if (op == FOP_PALETTE_COLOR_EFFECT) {
    // ---- C0/4A4E, the colour-effect record: vm_ops_screen.c's CtVmColorSlotOp (the service is FD/E5ED's). Same IP
    // convention and carry as op 0x88 below.
    CtHRet cs; cs.ip = nxt + sc->header; cs.carry = 1; cs.ok = 0;
    CtVmColorSlotOp(sc->mem->s, B - sc->header, addr + sc->header, &cs);
    s->addr = cs.ip - sc->header;
    return cs.carry ? 0 : 1;
  }
  if (op == FOP_OBJ_COLOR_EFFECT) {
    // ---- C0/4892, the per-object colour effect: vm_ops_screen.c's CtVmColorFx. The record lands in $0520 and the VM pass ticks it
    // (CtObjSlotService, src/core/room/objslot.c); the C mirrors stay for the renderer's rotation (palRot). The two allocating arms
    // exit CLC when the eight slots are taken (C0/491E / C0/4975). The IP is the ROM's (`4892 STY $C7`), so the body gets
    // `B - header`. field_op88_objslot.md.
    CtHRet cf; cf.ip = nxt + sc->header; cf.carry = 1; cf.ok = 0;
    CtVmColorFx(sc->mem->s, gRomImg, (int)gRomImgLen, B - sc->header, addr + sc->header, obj * 2, &cf);
    applyEffect(sc, obj, addr, op);
    s->addr = cf.ip - sc->header;
    return cf.carry ? 0 : 1;
  }
  if (op == FOP_IF_PC_IN_ROSTER || op == FOP_ADD_PC_TO_RESERVE || op == FOP_REMOVE_PC_FROM_ROSTER || op == FOP_ADD_PC_TO_PARTY ||
      op == FOP_MOVE_PC_TO_RESERVE || op == FOP_EQUIP_ITEM || op == FOP_DROP_PC_FROM_PARTY || op == FOP_COUNT_ITEM ||
      op == FOP_HEAL_ALL_PCS || op == FOP_HEAL_ALL_PCS_HP || op == FOP_HEAL_ALL_PCS_MP) {
    // ---- The $C2 party / roster family: C0/388D (0xCF), C0/38BE (0xD0), C0/38D3 (0xD1), C0/3919 (0xD3), C0/394E (0xD4),
    // C0/3A68 (0xD5), C0/37F9 (0xD7), C0/3E5C/3E6E/3E75 (0xF8/0xF9/0xFA); vm_ops_party.c's CtVmPartyGateFamily. With no ROM image
    // the gate takes the routine's own zero-fill arm. 0xD2 has its own arm below. field_party_gate_family.md.
    CtHRet pg; pg.ip = addr + sc->header; pg.carry = 1; pg.ok = 0;     // the ROM's IP, as runFunc passes it
    CtVmPartyGateFamily(sc->mem->s, gRomImg, (int)gRomImgLen, B - sc->header, addr + sc->header, &pg);
    pg.ip -= sc->header;
    g_ctVmPartyOps++;
    // CT_SLOTTRACE also prints each distinct (op, operand, resulting IP), so an operand read from the wrong source
    // (the ROM's $7F:2001 instead of this runner's body-relative script) shows. Deduped.
    if (gSlotTrace < 0) gSlotTrace = getenv("CT_SLOTTRACE") ? 1 : 0;
    if (gSlotTrace) {
      uint32_t key = 0x80000000u | ((uint32_t)op << 16) | ((uint32_t)B[addr + 1] << 8) | (uint32_t)(pg.ip & 0xFF);
      int k = 0;
      for (; k < gSlotSeenN; k++) if (gSlotSeen[k] == key) break;
      if (k == gSlotSeenN && gSlotSeenN < (int)(sizeof gSlotSeen / sizeof gSlotSeen[0])) {
        gSlotSeen[gSlotSeenN++] = key;
        printf("gateop: op=%02X arg=%02X ip %04X->%04X carry=%d\n", op, B[addr + 1], addr, pg.ip, pg.carry);
      }
    }
    s->addr = pg.ip;
    return pg.carry ? 0 : 1;      // this runner's protocol is inverted: 1 = yield, and carry 0 = yield
  }
  if (op >= FOP_CALL && op <= FOP_CALL_PARTY_WAIT_END) {
    // The call family C0/5FB6 (02), 607E (03), 6109 (04) and their party-slot forms 61E9 / 61FE / 6214 (05-07): move.c's
    // CtVmSchedFamily (vmSchedOp). A 04/07 parks on its own byte with the latch $7F0980,X armed and polls there on
    // every visit (61A7). call_wait_latch_preempt.md.
    return vmSchedOp(sc, s, B, addr, obj);
  }
  if (op == FOP_IF_PC_IN_PARTY) {                    // party-membership test (C0/38E8 -> C2/8C36
    // mode 0): byte1 = PC char id, byte2 = jump offset. The query scans the 3 active-party char ids at
    // $7E2980/81/82 (C2/8CD1, limit 3) and returns 0 if found, 0xFF if not; op 0xD2's BNE takes the jump when
    // the PC is absent. Target = (addr+2) + B[addr+2]; present falls through (addr+3).
    int pc = B[addr + 1], present = 0;
    for (int k = 0; k < 3; k++) if (r8(sc->mem, (int)WRAM_AT(BR_PARTY_CHAR_ID) + k) == pc) { present = 1; break; }
    s->addr = present ? nxt : (addr + 2 + B[addr + 2]);
    // C2/834D, the gate's epilogue, runs after every leaf of C2/8C36, this query included; this arm does not go
    // through the gate, so it is called here: it paints the three weapon rows (colours 13-15 of OBJ slots 5/6/7,
    // $7E:21BA/$21DA/$21FA, from bank $D1 via C2/F5ED), rebuilds the triple-tech flags and rescans the relics.
    CtVmC2Epilogue(sc->mem->s, gRomImg, (int)gRomImgLen);
    return 0;
  }
  // (0x2D, C0/66A5's skip-unless-held: vm_ops_flow.c's CtVmPadBranchFamily through vmSharedOp above)
  // (0x10-0x16 / 0x18, the jumps and the compare-and-branch ops: CtVmJumpCmpFamily through vmSharedOp above)
  if (op == FOP_WALK_TO_PARTY_OR_VIEW || op == FOP_WALK_HEADING || (op >= FOP_WALK_TO_OBJ && op <= FOP_WALK_TO_TILE_TIMED) ||
      (op >= FOP_MOVE_HEADING && op <= FOP_MOVE_TO_TILE_LOCAL) || op == FOP_FOLLOW_OBJ || op == FOP_FOLLOW_PARTY)
    return moveOp(sc, s, obj, addr, op);             // the move ops: vm_ops_move.c's CtVmMoverFamily (ct_vm_mover.c)
  if (op == FOP_SET_PLAYER_CONTROL) {               // explore mode: 0 = lock the player (C0/3C05: $011F)
    vmObjByteOp(sc->mem, &sc->actors[obj], B, sc->header, addr, obj);   // 3C0B STA $1F: the byte the A handler
    sc->explore = sc->mem->s[FR_PLAYER_CONTROL] ? 1 : 0;                           // (C0/1AC1), the treasure probe and the d-pad gate test
    s->addr = nxt;
    return 0;
  }
  if (op == FOP_WALK_PARTY_TO_TILES || op == FOP_REGROUP_PARTY) {
    // MOVEPARTY 0xD9 (C0/326C) and the hand-back 0xDA (C0/345A): vm_ops_party.c's CtVmPartyWalkFamily (vmPartyWalkOp).
    // field_d9_party_walk.md, scene439_control_release.md.
    return vmPartyWalkOp(sc, s, B, addr, obj);
  }
  if (op == FOP_COPY_TILES_REDRAW) {
    // C0/3DC5: the queued copy stages and yields: $013E/$0140/$0142 (16-bit), $0144, $0145 = $0144 & 7, `TSB $17`
    // bit 5, CLC. The copy is the main loop's, a frame later (the $0117 bit-5 service at the top of CtSceneTick:
    // C0/1770 -> `1790 JSR C0/AF4E`, then the style branch's frames with the event VM held).
    CtVmTileStageE5(sc->mem->s, B - sc->header, addr + sc->header);
    s->addr = nxt;
    return 1;
  }
  if (op == FOP_COPY_TILES) {                       // copy tiles (curtains/doors/switches), immediate
    ctTileCopyQueue(sc, B[addr + 1], B[addr + 2], B[addr + 3], B[addr + 4], B[addr + 5], B[addr + 6], B[addr + 7]);
    // E4's copy is C0/3D97's `JSR C0/AF4E` on the map in WRAM, the $7E:3000 the ROM's readers see (the door
    // handlers, C0/28E1, the next copy's source); the queue above is the render's copy (SceneData.l1t) and the
    // collision planes.
    CtVmTileCopyE4(sc->mem->s, B - sc->header, addr + sc->header);
    // The copy is immediate and the visit ends: `3DC0 LDX $C7 / INX / CLC / RTS`, so the op after E4 runs on the
    // object's next visit. (The slot-1 runner C0/595C ignores the carry.)
    s->addr = nxt;
    return 1;
  }
  if (op == FOP_ANIM_LOOP || op == FOP_ANIM_ONCE || op == FOP_ANIM_FRAME || op == FOP_ANIM_AUTO || op == FOP_ANIM_LOOP_0 ||
      op == FOP_ANIM_LOOP_1 || op == FOP_ANIM_REPEAT) {
    // ---- The animation family: C0/2E67 (0xAA), 2E9A (0xAB), 2F71 (0xAC), 2E8F (0xAE), 2E87 (0xB3), 2E8B (0xB4), 2F01
    // (0xB7); vm_ops_anim.c's CtVmAnimFamily. A blocking 0xAB/0xB7 ends on one byte: C0/2E9C `LDA $7F0B01,X` / 2EA2 `DEC A / BEQ`,
    // driven 2 -> 1 by the frame legs. The carry is the handler's. anim_family_delegation.md.
    uint8_t* W = (uint8_t*)sc->mem; int X = obj * 2;
    uint8_t pre0 = W[FV_OBJ_ANIM_PLAY + X], pre1 = W[FV_OBJ_ANIM_ONCE_ID + X], pre2 = W[FV_OBJ_ANIM_MODE + X], pre3 = W[FV_OBJ_ANIM_PHASE + X],
            pre4 = W[FV_OBJ_ANIM_TIMER + X], pre5 = W[FV_OBJ_STATIC_FRAME + X], pre6 = W[FV_OBJ_ANIM_OP_STATE + X];
    CtHRet ah; ah.ip = addr; ah.carry = 1; ah.ok = 0;
    CtVmAnimFamily(sc->mem->s, B, addr, X, &ah);
    int changed = pre0 != W[FV_OBJ_ANIM_PLAY + X] || pre1 != W[FV_OBJ_ANIM_ONCE_ID + X] || pre2 != W[FV_OBJ_ANIM_MODE + X] ||
                  pre3 != W[FV_OBJ_ANIM_PHASE + X] || pre4 != W[FV_OBJ_ANIM_TIMER + X] || pre5 != W[FV_OBJ_STATIC_FRAME + X] ||
                  pre6 != W[FV_OBJ_ANIM_OP_STATE + X];
    ctAnimSyncActor(&sc->actors[obj], W, X);
    // The renderer restarts its playback on a generation change. Every animeset/shape issue is a restart in the ROM
    // too (STZ $1681 / STZ $1601); a 0xAB/0xB7 park visit writes nothing and must not restart the anim it waits on.
    if (changed || (op != FOP_ANIM_ONCE && op != FOP_ANIM_REPEAT)) sc->actors[obj].animGen++;
    g_ctVmAnimOps++;
    s->addr = ah.ip;
    return ah.carry ? 0 : 1;
  }
  // 0xE6 (C0/3DF4, the per-layer drift $1D24-$1D29 + $1D4D; the camera bit feeds the commit accumulate 9238) and 0xF4
  // (C0/3D84, the auto-scroll mode $01BC; 0 also zeroes $1D4E/$1D4F) run vm_ops_screen.c's CtVmScrollFamily through vmSharedOp.
  if (op == FOP_WAIT_BRIGHTNESS_FADE || op == FOP_WAIT_COLOR_MATH_FADE) {
    // C0/3CFD / C0/3D7A, the waits on $0118: bit 1 (op 0xF0's timed fade, cleared by C0/1F24) and bit 3 (op 0xF1's
    // colour-math fade, cleared by C0/1F5A when $0121 reaches $0122). `TYX / LDA $18 / BIT #n / BNE / INX / CLC / RTS`:
    // set parks on the op, clear advances; CLC either way, so the visit ends (vmFadeOp).
    CtHRet fh; vmFadeOp(sc->mem, B, sc->header, addr, obj, &fh);
    s->addr = fh.ip - sc->header;
    return 1;
  }
  if (op == FOP_CHANGE_LOCATION) {
    // ChangeLocation with fade (C0/3AB7, D = $0100; vm_ops_exit.c's CtVmChangeLocFade, the graded body): unless $0117 bit 7 is
    // already set, $D9 = the first word, $0112 = its nine-bit location, $0114 = the tile word, $0116 = the facing (+ bit
    // 7), $0117 |= 0x80, $0119 = 0x0F; the visit ends with the IP on this op either way (the skip path C0/3AEE too: the
    // ROM's replay guard). The commit is the field frame's (C0/0C8A). field_op_e0_fadechange.md.
    uint8_t was = (uint8_t)ram8(sc->mem, FR_TRANSFER_REQ);
    CtHRet h; CtVmChangeLocFade(sc->mem->s, B - sc->header, addr + sc->header, &h);
    if (!(was & 0x80)) {
      const uint8_t* w = sc->mem->s;
      sc->bright = 0x0F;                      // 3AE7 LDA #0F / 3AE9 STA $19: the NMI of this frame shows it (C0/EC4E)
      sc->lcLoc = (w[FR_DEST_LOCATION] | (w[FR_DEST_LOCATION + 1] << 8)) & 0x01FF;   // mirror for the field consumer (read at commit time)
      sc->lcFacing = w[FR_DEST_FACING] & 3;
      sc->lcX = w[FR_DEST_TILE_X];
      sc->lcY = w[FR_DEST_TILE_Y];
      sc->lcStyle = 0;
    }
    s->addr = h.ip - sc->header;
    return 1;                                 // park: s->addr stays on the op, visit ends
  }
  if (op == FOP_CHANGE_LOCATION_LOCAL) {
    // C0/3B9E: op 0xE0 with the destination in four locals (vm_ops_exit.c CtVmChangeLocVars). It parks like 0xE0 and the
    // same drain (C0/0C8A, top of CtSceneTick) commits $0112/$0114/$0116. Its IP delta is zero on both paths (3BA2
    // `STY $C7` saves the entry IP before the INYs, 3BFE `LDX $C7` restores it).
    uint8_t e2was = (uint8_t)ram8(sc->mem, FR_TRANSFER_REQ);
    CtHRet h; CtVmChangeLocVars(sc->mem->s, B - sc->header, addr + sc->header, &h);
    if (!(e2was & 0x80)) sc->bright = 0x0F;   // the fire path's 3BFA LDA #0F / 3BFC STA $19, shown by this frame's NMI
    s->addr = h.ip - sc->header;
    return 1;                                 // CLC on both paths: park, visit ends
  }
  if (op == FOP_CHANGE_LOCATION_NOW_NO_RAMP || op == FOP_CHANGE_LOCATION_NOW) {
    // The non-returning half of the family. 0xE1 = C0/3B4B, 0xDF = C0/3B98 (`LDA #01 / STA $1E / BRA ->3B4B`): the stores
    // into $0112 / $0114 / $0116, the vblank-flag spin (3B71), C0/0B4E (3B76), the location copies (3B79, 3B85) and the
    // reboot (3B91). Here the stores are made, the visit parks on the op, and the host performs the rest at the vblank
    // (the host, 'THE DF/E1 REBOOT'). field_op_e0_fadechange.md.
    if (sc->rebootReq) return 1;                    // (a dead main loop never gets back here: no second staging)
    if (op == FOP_CHANGE_LOCATION_NOW_NO_RAMP) setRam8(sc->mem, MR_FIELD_LOAD_RAMP_SKIP, 1);  // 3B98 LDA #01 / 3B9A STA $1E
    int word = B[addr + 1] | (B[addr + 2] << 8);
    setRam8(sc->mem, TMP_DEST_OPERAND, word & 0xFF);   // 3B53 STA $D9 (16-bit)
    setRam8(sc->mem, TMP_DEST_OPERAND + 1, (word >> 8) & 0xFF);
    setRam8(sc->mem, FR_DEST_LOCATION, word & 0xFF);   // 3B55 AND #01FF / 3B58 STA $12 (16-bit)
    setRam8(sc->mem, FR_DEST_LOCATION + 1, (word >> 8) & 0x01);
    setRam8(sc->mem, FR_DEST_TILE_X, B[addr + 3]);   // 3B60 STA $14 (16-bit)
    setRam8(sc->mem, FR_DEST_TILE_Y, B[addr + 4]);
    setRam8(sc->mem, FR_DEST_FACING, ((B[addr + 2] >> 1) & 0x0F) | (B[addr + 2] & 0x80));   // 3B64-3B6F
    sc->rebootReq = 1;
    return 1;                                       // park: s->addr stays on the op
  }
  applyEffect(sc, obj, addr, op);
  s->addr = nxt;
  // The CLC-only ops: they advance the IP and end the visit. Each handler was traced from its C0/5D6E entry to its RTS and
  // ends CLC with no SEC verdict; confirm a new op the same way before adding it. The list with every handler's address:
  // field_tick.md.
  if (op == FOP_SHOW || op == FOP_HIDE || op == FOP_SHOW_OBJECT || op == FOP_HIDE_OBJECT || op == FOP_HIDE_SELF_FOR_BATTLE ||  // C0/4CD9 tail
      op == FOP_CAPTION_CLEAR_PAGE_0 || op == FOP_SET_BG3_SCROLL || op == FOP_ANIM_FRAME ||  // C0/3ED6 3EE6 2F71
      op == FOP_COPY_TILES || op == FOP_COPY_TILES_REDRAW ||                 // C0/3D97 3DC5 (tile copy)
      op == FOP_PLAY_SOUND || op == FOP_PLAY_SONG || op == FOP_SOUND_COMMAND || op == FOP_WAIT_MUSIC_FADE ||
          op == FOP_WAIT_SONG_END ||   // C0/3C11 3C2F 3C98 3CBC 3CC5
      op == FOP_FADE_BRIGHTNESS ||                                           // C0/3CD0
      // 0x2B (C0/3EDE) and 0x32 (C0/3EE2) are `LDA #n / BRA ->3ED8` into 0x2A's tail:
      //     3ED6: LDA #04 / 3ED8: TSB $54 / TYX / INX / CLC / RTS
      // differing only in the bit written to $54 (04 / 08 / 10). 0xFE (C0/3F26) has one reachable RTS,
      // `3FAB: LDX $C7 / 3FAD: CLC / 3FAE: RTS`, IP +18.
      op == FOP_CAPTION_CLEAR_PAGE_1 || op == FOP_CAPTION_WRITE || op == FOP_QUAD_WINDOW ||  // C0/3EDE 3EE2 3F26
      // The C0/554B family, all ten, one tail: `554D STA $1600,X / STZ $1601,X / 5553 TYX / INX / CLC / RTS` (0xA6 enters
      // at 5545; the self ops reach 554B `LDX $6D`, the cross-object ones 554D with X still the operand). The effect is
      // vm_ops_move.c's CtVmFacingFamily. field_tick.md.
      op == FOP_FACE_UP || op == FOP_FACE_DOWN || op == FOP_FACE_LEFT || op == FOP_FACE_RIGHT ||
      op == FOP_OBJECT_FACE_UP || op == FOP_OBJECT_FACE_DOWN || op == FOP_OBJECT_FACE_LEFT || op == FOP_OBJECT_FACE_RIGHT ||
      op == FOP_SET_FACING || op == FOP_SET_FACING_LOCAL) return 1;           // C0/5535..5593 -> 554B
  // 0xA8 / 0xA9 (C0/55A0 / C0/5605, face toward an object / a party slot's object) end the same way once they have
  // set the facing: `55FB TYX / INX / INX / CLC / RTS`. Only the decline (the target's $1100 bit 7, `55AC BMI ->5600`)
  // takes `5600 TYX / INX / INX / SEC / RTS` and lets the visit run on.
  if (op == FOP_FACE_OBJ || op == FOP_FACE_PARTY) {
    int off = (op == FOP_FACE_OBJ) ? B[addr + 1] : vmSlotTarget(sc->mem, op, B[addr + 1]);
    return (ram8(sc->mem, FV_OBJ_STATE + (uint32_t)off) & 0x80) ? 0 : 1;
  }
  // The runner's carry is "may the visit keep spending its op budget" (C0/5AB4 `BCC ->5ABA` ends the visit, `DEC $67 / BNE
  // ->5AA3` loops), not "did the handler advance the IP" (C0/5ABC-5ABF writes X back into $1180,X on both paths).
  // CT_VM_UNHANDLED=1 reports an op that gets here without moving the IP: no case in this runner, so every visit re-runs
  // it until the five-op budget is spent.
  if (s->addr == addr && getenv("CT_VM_UNHANDLED"))
    fprintf(stderr, "vm-unhandled: op %02X obj%d ip %04X\n", op, obj, addr);
  return 0;
}

// Linear-scan a function from `addr` for the first set-table op (0xB8), returning its
// table file-addr or -1 (stops at a Return). Aligned via op_len from a real entry point.
static int scanForTable(const uint8_t* B, int blen, int addr) {
  for (int k = 0; addr >= 0 && addr < blen && k < 256; k++) {
    uint8_t op = B[addr]; int ln = opLen(B, addr);
    if (addr + ln > blen) return -1;
    if (op == FOP_SET_STRING_TABLE) return (B[addr + 1] | (B[addr + 2] << 8) | (B[addr + 3] << 16)) - 0xC00000;
    if (op == FOP_RETURN) return -1;                    // Return ends this function
    addr += ln;
  }
  return -1;
}
// Pre-seed the dialogue string table: scan obj 0's function slots for an op 0xB8 (the slot varies by
// scene), then any object's. Read-only; live 0xB8 ops update sc->tbTable during play.
static void captureTable(CtScene* sc) {
  for (int sl = 0; sl < 16; sl++) {
    int t = scanForTable(sc->body, sc->blen, fpPtr(sc, 0, sl));
    if (t >= 0) { sc->tbTable = t; return; }
  }
  for (int o = 1; o < sc->nobj; o++)
    for (int sl = 0; sl < 16; sl++) {
      int t = scanForTable(sc->body, sc->blen, fpPtr(sc, o, sl));
      if (t >= 0) { sc->tbTable = t; return; }
    }
}

// The party $7E:2980-82 persists across a load: the ROM's load reads it and never writes it
// (`0C34 LDA $7E2980 / 0C38 STA $94`, wram_lifetime.md sec. 4). The new-game default is memBoot's.
void CtSceneGetParty(const CtScene* sc, int* a, int* b, int* c) {
  if (a) *a = sc ? ram8((Mem*)sc->mem, BR_PARTY_CHAR_ID) : -1;
  if (b) *b = sc ? ram8((Mem*)sc->mem, BR_PARTY_CHAR_ID + 1) : -1;
  if (c) *c = sc ? ram8((Mem*)sc->mem, BR_PARTY_CHAR_ID + 2) : -1;
}

// Location song carry ($7E29AE and the $1E00-$1E03 staging; C0/1B53, disasm/notes/audio_commands.md sec. 7).
// The loader runs C0/092B -> 1B53 (song) -> 0960 (map, script), so the song is set before the scene's init,
// and an init op 0xEA overrides it. The host computes the song from the $F6 record before CtSceneCreate,
// which writes it ahead of the init pass. -1 = the location declines (record bit 7, C0/1B7D BMI) or no ROM.
int g_carrySong = -1;
void CtSceneSetCarrySong(int song) { g_carrySong = song; }
int g_loadSongPrice = -1;   // the last scene load's C0/1B8B JSL, as the sink priced it (frames << 10 | end line)
int CtSceneLoadSongPrice(void) { return g_loadSongPrice; }

// New-game ATB-mode selector, A confirm (C2/E24C, disasm/notes/battle_atbmode.md sec. 1.4): row 0 (Active)
// sets $2990 bit 6 (TSB), row 1 (Wait) clears it (TRB). The other config bits are left alone.
void CtSceneSetAtbMode(CtScene* sc, int active) {
  if (!sc) return;
  int v = ram8(sc->mem, BR_CONFIG_ATB);
  v = active ? (v | 0x40) : (v & ~0x40);
  setRam8(sc->mem, BR_CONFIG_ATB, v);
}

// `w` NULL: the scene owns a private, freshly booted image and frees it with itself (harness modes).
// `w` non-NULL: build on the host's process-lifetime image, which is neither cleared nor freed here. The
// caller runs CtWramLocationLoad() first, so a scene rebuild (state reload) is not a location change.
CtScene* CtSceneCreateIn(CtWram* w, const uint8_t* raw0, int rawLen, const uint8_t* gmem, int sceneNo) {
  if (rawLen < 1) return NULL;
  CtScene* sc = (CtScene*)CtNeedZero(1, sizeof *sc);
  if (!sc) return NULL;
  sc->mem = (Mem*)w;
  if (!sc->mem) {
    sc->mem = (Mem*)CtNeed(sizeof *sc->mem);
    if (!sc->mem) { free(sc); return NULL; }
    sc->ownMem = 1;
    memInit(sc->mem, NULL);                          // gmem is copied in below
  }
  memset(gUnplMover, 0, sizeof gUnplMover);          // no object of this scene has moved yet
  g_leadHeld = 0;
  sc->tbTable = -1; sc->tbTableAtShow = -1;
  sc->tbPendChoice = -1;            // no decision pending (0 is a valid option LINE)
  sc->rgBase = -1; sc->d9Base = -1;
  // The location load's object-table fill: every $0F80,X (the op 0x8E sprite-priority byte) starts at
  // 0x80 (auto) and $0F81,X (the OBJ palette attribute) at 0, before any script runs. Only op 0x8E
  // (C0:4C7F) and the allocator (C0:724B) write them later. CtSceneActorPrio reads this byte, so an
  // object that never runs `8E` is auto, while `8E 00` is a fixed priority 0.
  for (int k = 0; k < 64; k++) { setRam8(sc->mem, FV_OBJ_PRIO_MODE + (uint32_t)k * 2, 0x80); setRam8(sc->mem, FV_OBJ_PALETTE + (uint32_t)k * 2, 0); }
  // The engine's own programs in the script image at their ROM addresses: C0/5CEC copies C0:5D37 -> $7F3700 (the
  // battle-return regroup, IP 16FF), C0:5D50 -> $7F3720 / 3740 / 3760 (op 0xD9's walk programs, IP 171F / 173F / 175F) and
  // C0:5D68 -> $7F3780, i.e. raw[0x1700..0x1785]. The gap reads 0 (op 0x00, Return). battle_forest_return.md AD.3a.
  size_t sysHi = 0x1786, cap = ((size_t)rawLen + 8 > sysHi ? (size_t)rawLen + 8 : sysHi) + 8;
  sc->raw = (uint8_t*)CtNeedZero(cap, 1);
  if (!sc->raw) { free(sc); return NULL; }
  memcpy(sc->raw, raw0, rawLen); sc->rawLen = rawLen;
  memcpy(sc->raw + SCRIPT_AT(FV_REGROUP_PROGRAM), ctRegroupReturn, sizeof ctRegroupReturn);   // C0/5CF8 MVN
  for (int k = 0; k < 3; k++)
    memcpy(sc->raw + SCRIPT_AT(FV_WALK_PROGRAM) + 0x20 * k, ctRegroupD9, sizeof ctRegroupD9); // C0/5D06 / 5D14 / 5D22
  memcpy(sc->raw + SCRIPT_AT(FV_SHOVE_PROGRAM), ctRegroupTail, sizeof ctRegroupTail);   // C0/5D2F
  // The image is also written to WRAM, where C0/56D4 and the MVNs put it. The runner reads its private copy,
  // but WRAM readers such as CtSceneSeedFromWram take each object's current op from $7F:2001 + IP.
  { uint8_t* img = (uint8_t*)sc->mem + FV_SCRIPT_IMAGE;   // $7F:2000 in the flat 128 KB image
    memcpy(img, sc->raw, (size_t)rawLen);                                 // C0/56D4
    memcpy(img + SCRIPT_AT(FV_REGROUP_PROGRAM), sc->raw + SCRIPT_AT(FV_REGROUP_PROGRAM), 0x86); }   // C0/5CEC's four MVNs ($7F3700-$7F3785)
  const uint8_t* raw = sc->raw;
  int count = raw[0]; if (count > 64) count = 64;
  sc->nobj = count; sc->header = raw[0] * 32;
  if (1 + sc->header > rawLen) { sc->body = raw; sc->blen = 0; return sc; }
  sc->body = raw + 1 + sc->header; sc->blen = rawLen - 1 - sc->header;
  sc->rgBase = SCRIPT_IP(FV_REGROUP_PROGRAM) - sc->header;   // IP 16FF / 171F as body offsets (body = raw+1+header)
  sc->d9Base = SCRIPT_IP(FV_WALK_PROGRAM) - sc->header;
  sc->blen = (int)(cap - 8) - 1 - sc->header;         // addressable through $7F3785 (the programs are CALL targets)
  sc->playerLoaded = 0;
  sc->playerObj = 1;                                   // cache the lead-PC object: first obj whose init
  // (fn0) runs op 0x57 (load PC slot 0) or `80 00` (char-id 0). The roster is not committed yet here, so
  // op 0x80 matches char-id 0, the default lead; the live op 0x80 handler does the full $7E2980 match.
  for (int o = 0; o < sc->nobj; o++) {
    int a = fpPtr(sc, o, 0); int found = 0;
    for (int k = 0; a >= 0 && a < sc->blen && k < 32; k++) {
      uint8_t op = sc->body[a];
      if (op == FOP_LOAD_CRONO) { sc->playerObj = o; found = 1; break; }
      if (op == FOP_LOAD_PC && sc->body[a + 1] == 0x00) { sc->playerObj = o; found = 1; break; }  // `80 00` = lead char-id 0
      if (op == FOP_RETURN) break;
      a += opLen(sc->body, a);
    }
    if (found) { sc->playerLoaded = 1; break; }
  }
  // Story flags: copied in only when the caller supplies them. The ROM never rewrites $7F:0000-01FF on a
  // load (wram_load_census.md sec. 5), so a NULL gmem on a host image leaves the live flags alone.
  if (gmem) memcpy(sc->mem->g, gmem, 0x200);
  // C0/56B0's other scene-load fills: the 30 OBJ slots ($0B88, C0/6F79), the arena owners ($0BC0,
  // C0/E935), the whole $0E00 page (C0/B204; C0/A9CD links an object only if $0E01,X is negative) and a
  // (00, FF) pair per object from $0F00 (C0/A7E9). Written directly, not through w8: they are load
  // constants, not frame-loop stores, and stay out of the write mask.
  CtObjSceneInit(sc->mem->s, sc->nobj);
  // C0/571A-58AA, the per-object default fill (between the $7F:0200 and $7E:1900 DMA clears): `$1000,X`
  // back to 4, which clears the op 0x0B pause bit the activate guard C0/5AD1 tests, and `$1100,X` to 0x80
  // for all 63 entries before the scene's objects get 0x07. So a pause never carries into the next
  // location. `raw + 1` is the script's fn-pointer table; the fill copies each slot-0 word into $1180.
  CtObjSceneDefaults(sc->mem->s, raw + 1, sc->nobj);
  gE0CWait = 0;                                       // (a scene loaded over a hold: C0/264F is the old main loop's)
  // Active party char-ids ($7E2980-82, read by op 0xD2's membership test C2/8C36) and the reserve roster
  // $2983-$2988, on a private image only. A host image holds the live party, and re-seeding it would drop
  // followers at every door. The private path uses w8() so the write mask claims these for --vmdiff.
  if (sc->ownMem) {
    setRam8(sc->mem, BR_PARTY_CHAR_ID, 0x00); setRam8(sc->mem, BR_PARTY_CHAR_ID + 1, 0x80); setRam8(sc->mem, BR_PARTY_CHAR_ID + 2, 0x80);
    for (int rsv = 3; rsv < 9; rsv++) w8(sc->mem, (int)WRAM_AT(BR_PARTY_CHAR_ID) + rsv, 0x80);
  }
  // The location song, staged before the init pass (see g_carrySong; audio_commands.md sec. 7): C0/1B5F-1B73 stages the
  // $81 (00,FF,FF) stop in $1E00-$1E03, C0/1B7F-1B86 commits the shadow and the $10 play command; plain WRAM, with or
  // without an APU. A held song (C0/1B53, $7F01ED non-zero) takes C0/1B59: no stop, no $F6 record, and the current song is
  // re-posted.
  g_loadSongPrice = -1;
  if (ram8(sc->mem, B7_IMAGE(B7_SONG_HELD))) {
    setRam8(sc->mem, BR_SOUND_CMD + 1, ram8(sc->mem, MR_FIELD_SONG_ID)); setRam8(sc->mem, BR_SOUND_CMD, 0x10);   // C0/1B59 -> C0/1B83-1B88
    g_loadSongPrice = vmSoundPostMem(sc->mem, sc->blen, 12);                     // C0/1B8B JSL C7:0004
  } else {
    setRam8(sc->mem, BR_SOUND_CMD + 1, 0x00); setRam8(sc->mem, BR_SOUND_CMD + 2, 0xFF);
    setRam8(sc->mem, BR_SOUND_CMD + 3, 0xFF); setRam8(sc->mem, BR_SOUND_CMD, 0x81);
    // C0/1B73 posts the $81 (`JSL C7/0004`) before the play command is staged over it; the $10 gets its
    // own JSL at C0/1B8B. The $81 resets master volume to FF, so a fade left by the title's exit does not
    // carry into the next song. Inert with no sink (CT_NOAUDIO). The post's C7 time (~15k cycles) is part
    // of the load, and the $10 below starts on the line it returns on.
    int songLn = 12, songFr = 0, songAny = vmSoundPostAcc(sc->mem, sc->blen, &songLn, &songFr);
    if (g_carrySong >= 0) {
      setRam8(sc->mem, MR_FIELD_SONG_ID, g_carrySong & 0xFF);
      setRam8(sc->mem, BR_SOUND_CMD + 1, g_carrySong & 0xFF); setRam8(sc->mem, BR_SOUND_CMD, 0x10);
      // Posted inside the load too (C0/1B8B `JSL C7/0004`), so a song upload adds to the load's black frames
      // (field_load_cost.md sec. 7). The host adds its price to the load (CtSceneLoadSongPrice).
      songAny |= vmSoundPostAcc(sc->mem, sc->blen, &songLn, &songFr);            // C0/1B8B
    }
    if (songAny) g_loadSongPrice = (songFr << 10) | songLn;
  }
  sc->bright = 15; sc->brightTarget = 15;
  sc->explore = 1; sc->moveLock = 0;                 // default free; the scene's startup
  for (int n = 0; n < count; n++) {                  // functions may lock it (op 0xE3 00)
    CtVmActor* a = &sc->actors[n];
    a->sprite = -1; a->x = 0; a->y = 0; a->px16 = -1; a->py16 = -1; a->facing = 1; a->draw = 0; a->dead = 0; a->defined = 0; a->hasPos = 0; a->result = 0;
    a->animSeedFrame = -1;
    a->solid = 0; a->colorFx = 0; a->colorGated = 0;   // $1B01 default 0; the load-sprite ops (0x80-0x83,
                                                       // C0/45A0 etc.) set solid=1, op 0x84 overrides.
                                                       // Sprite-less objects stay non-solid.
    a->cadPause = 0;               // $1000 bit7 clear until op 0x0B / seed
    a->moveAnim = 4;               // $1000 spawn cadence default = 4 (every non-PC event object);
  }                                //   op 0x87 or a PC loader (-> 1) overrides it in fn0
  // The speed $1A00,X, the collision gates $1C80,X and the snap byte $1C81,X hold the fill's 10 / 03 / 00 here
  // (C0/57FE-5812 and 5846-585A, CtObjSceneDefaults); fn0's own 0x89 / 0x0D / 0x0E store over them, as in the ROM.
  gLoadPostOn = gLoadPostMode;                       // C0/5709 and C0/56C8 run at the load's end (gLoadPost, above)
  setRam8(sc->mem, FV_OP82_LOAD_COUNT, 0);           // C0/58DC STZ $73: op 0x82's party-slot counter (C0/4665 / 46D9)
  gOpCostOn = gOpCostMode; gOpCostWhy = NULL;       // a load the host prices: its ops are priced as they run
  gOpCostSum = 0; gOpCostN = 0;
  for (int n = 0; n < count; n++) {
    // C0/58ED / 58F0, the init runner's head for every object (inactive ones included; 58F3's BMI comes
    // after): `STZ $1B01,X / STZ $1B80,X` under the REP #20 of 58E2, so two 16-bit clears -- $1B01/$1B02
    // (the solid byte and the next object's $1B00) and $1B80/$1B81 (op 0x7A's jump flag and gravity).
    // A jump left in one location (C0/4E1E) therefore never carries into the next.
    setRam16(sc->mem, FV_OBJ_SOLID + (uint32_t)n * 2, 0); setRam16(sc->mem, FV_OBJ_ARC_ARMED + (uint32_t)n * 2, 0);
    gLoadPostObjsLeft = count - 1 - n;
    int slot0 = (raw[1 + n * 32] | (raw[1 + n * 32 + 1] << 8)) - sc->header;
    int stopAddr = -1, stopOp = -1;
    if (slot0 >= 0 && slot0 < sc->blen) {
      int br2[2] = { sc->bright, sc->brightTarget };
      runFunc(sc->body, sc->blen, sc->header, n, count, slot0, sc->mem, sc->actors, &sc->explore, br2, &stopAddr, &stopOp, sc);
      sc->bright = br2[0]; sc->brightTarget = br2[1];
    }
    CtSS* s = &sc->st[n];
    memset(s->ret, 0, sizeof s->ret); s->prio = 7; s->tb = 0; s->nm = 0;
    // The countdown $1001,X is what the load left: the fill's 00 (C0/5786, CtObjSceneDefaults), re-armed only
    // by an fn0 op 0x87 (C0/488B, runFunc). So the first queue build after a load (C0/59F0 `LDA $01,X / BEQ
    // ->5A01`) enqueues every object, and an object of period 4 makes its first visit at once.
    s->dc = ram8(sc->mem, FV_OBJ_SCHED_COUNTDOWN + (uint32_t)n * 2);
    s->waitObj = -1; s->waitPrio = 0;   // (the wait counter is $7F0A01: the load clears that page)
    if (stopOp == FOP_RETURN) s->addr = stopAddr + 1;
    else if (stopOp == FOP_PC_CONTROLLER_ONCE || stopOp == FOP_PC_CONTROLLER || stopOp == FOP_YIELD ||
        stopOp == FOP_HALT) s->addr = stopAddr;
    else s->addr = -1;
    // C0/5915-591B, the init runner's IP writeback: `LDA $7F2001,X / BEQ ->5915` leaves the loop on fn0's
    // terminator, then `INX / TXA / LDX $6D / STA $1180,X` commits the address after it (the fill at
    // C0/571A had seeded fn0's start there).
    if (s->addr >= 0) { uint32_t ipw0 = (uint32_t)(s->addr + sc->header);   // = CTW_IPOFF (ct_vm_priv.h)
      setRam8(sc->mem, FV_OBJ_IP + (uint32_t)n * 2, ipw0 & 0xFF);
      setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)n * 2, (ipw0 >> 8) & 0xFF); }
    sc->hasTask[n] = 0;
    sc->folRoamPrev[n] = 1;                  // conga: "was roaming" so f0 is not treated as a resume
  }
  // `$1100,X` and the party-slot -> object table $0197/$0199/$019B stand as the load left them: the fill's 07
  // (CtObjSceneDefaults), the load ops' own stores (C0/426A for a PC), op 0x0A's 80. field_party_slot_table.md.
  // The lead is $0197, the object the slot-0 PC loaded into (C0/426A), not the first object whose fn0 has op
  // 0x57: op 0x57 is Crono's load (0x5C Marle, 0x62 Lucca, 0x6A Robo, 0x68 Frog, 0x6C Ayla, 0x6D Magus) and
  // loads nothing when he is not in the party. The scan above is the fallback when $0197 = 80.
  { int v = ram8(sc->mem, FV_PARTY_LEAD);
    if (!(v & 0x80) && v / 2 < count) { sc->playerObj = v / 2; sc->playerLoaded = 1; } }
  // Op 0x88 colour-effect gating (C0/4892): the port bakes the palette into the sprite instead of loading it, so the
  // emitter (a script with an op 0x88 blob, cmd 0x80-0x8F) and the objects on its init tile are colorGated and drawn
  // only while the effect is active. Stand-in for the palette load (not ported). field_op88_objslot.md.
  for (int n = 0; n < count; n++) {
    int emit = 0;
    for (int fn = 0; fn < 16 && !emit; fn++) {
      int a = fpPtr(sc, n, fn);
      for (int k = 0; a >= 0 && a < sc->blen && k < 512; k++) {
        uint8_t op = sc->body[a]; int ln = opLen(sc->body, a);
        if (a + ln > sc->blen) break;
        if (op == FOP_OBJ_COLOR_EFFECT) { uint8_t c = sc->body[a + 1]; if (c >= 0x80 && c < 0x90) { emit = 1; break; } }
        if (op == FOP_RETURN) break;
        a += ln;
      }
    }
    if (emit && sc->actors[n].defined && sc->actors[n].hasPos && sc->actors[n].sprite >= 7) {
      sc->actors[n].colorGated = 1;
      int tx = (int)vmPosX(sc, n) >> 4, ty = (int)vmPosY(sc, n) >> 4;     // pair the co-located effect sprite
      for (int j = 0; j < count; j++)                            // (vortex spr 94 + 95 at the same tile)
        if (sc->actors[j].defined && sc->actors[j].hasPos && sc->actors[j].sprite >= 7 &&
            ((int)vmPosX(sc, j) >> 4) == tx && ((int)vmPosY(sc, j) >> 4) == ty)
          sc->actors[j].colorGated = 1;
    }
  }
  sc->touchHit = -1;                            // = the ROM's $01EB "nothing" (0x80) at scene entry
  (void)sceneNo;                                     // unused: the engine has no per-scene branches
  // Scene-entry hook: C0/56C8 runs obj 0's function 1 through C0/595C, to the 00 terminator, ignoring each op's carry
  // (CtSceneRunObj0Slot1). A handler that parks would spin the ROM forever; the port stops there.
  // obj0_slot1_runner.md.
  gLoadPostObjsLeft = 0;
  if (count > 0) {
    CtSceneRunObj0Slot1(sc, "C0/56C8");
    sc->st[0].prio = 7;                              // C0/595C leaves $1001 alone: obj0 keeps the load's count, or the
                                                     //   one an op 0x87 in fn1 re-armed (C0/488B)
  }
  // C0/56CB-56D3, the load's last step: `LDA #0B / JSL C2/8004`, the $C2 party gate's leaf 11 (C2/8C5A RTS), run
  // for its epilogue C2/834D, which repaints the weapon rows $21BA/$21DA/$21FA (vm_menu_calls.c CtVmC2LoadTail).
  if (gRomImg) {                                       // (a harness without the ROM image has no bank $D1/$FF to read)
    int x = (count > 0) ? fpPtr(sc, 0, 1) : 0;         // 595C LDA $7F2003 / TAX
    CtVmC2LoadTail(sc->mem->s, gRomImg, (int)gRomImgLen, x & 0xFF, g_initLastOp & 0xFF); }
  gLoadPostOn = 0; gOpCostOn = 0;
  if (getenv("CT_SHOWVORTEX"))       // DEBUG: run the emitter's open fn (its fn3 starts with op 0x88) to arm colorFx
    for (int n = 0; n < count; n++) if (sc->actors[n].colorGated) {
      int op3 = fpPtr(sc, n, 3);
      if (op3 >= 0 && op3 < sc->blen && sc->body[op3] == FOP_OBJ_COLOR_EFFECT) {
        int la = sc->st[n].addr;
        sc->st[n].addr = op3; sc->st[n].prio = 0; ctSetDc(sc, n, 1);
        for (int g = 0; g < 200 && sc->st[n].addr >= 0; g++) if (step(sc, n)) break;
        sc->st[n].addr = la; sc->st[n].prio = 7; ctSetDc(sc, n, 1);
      }
    }
  captureTable(sc);
  // Seed $1A81 (the script visibility flag the activation pass reads) from the init pass's `draw`.
  // Ops 0x90/0x91/0x7E maintain it from here on; without the seed an object visible without an explicit
  // show would read 0 and stay inactive.
  for (int o = 0; o < sc->nobj; o++)
    setRam8(sc->mem, FV_OBJ_VISIBLE + (uint32_t)o * 2,
       sc->actors[o].draw == 0 ? 0x01 : (sc->actors[o].draw == 2 ? 0x80 : 0x00));
  // No palette sweep here: C0/B0E6 needs the camera. The host runs it on entry (CtScenePalSweepEntry).
  return sc;
}

CtScene* CtSceneCreate(const uint8_t* raw0, int rawLen, const uint8_t* gmem, int sceneNo) {
  return CtSceneCreateIn(NULL, raw0, rawLen, gmem, sceneNo);
}

void CtSceneGetFlags(const CtScene* sc, uint8_t* out0x200) { memcpy(out0x200, sc->mem->g, 0x200); }
// C0/9DC3 (BRL from C0/5926, the end of the load's object pass), its WRAM half: zeroes the ring ($01AB-$01AD,
// $7F0C00..), sets $0155 from $6A and the party's priority pairs $0C00/$0C01,X from $6E/$6F. The host runs the tile
// half (C0/9AC8 / 9AD3); `onMap` = 0 when the fetch fell off the map. field_obj_priority_pair.md.
void CtSceneArrivalPriorities(CtScene* sc, int onMap, uint8_t z6a, uint8_t p6e, uint8_t p6f) {
  if (!sc) return;
  Mem* m = sc->mem;
  setRam8(m, FV_RING_HEAD, 0); setRam8(m, MR_FIELD_FOLLOW_RING_CURSOR, 0); setRam8(m, MR_FIELD_FOLLOW_RING_CURSOR + 1, 0);
  setRam8(m, FV_RING_VEL_X, 0); setRam8(m, FV_RING_VEL_Y, 0); setRam8(m, FV_RING_PREADJ_X, 0); setRam8(m, FV_RING_PREADJ_Y, 0);
  if (!onMap) return;
  setRam8(m, FR_LEAD_PLANE, z6a ? z6a : 1);
  uint32_t x = ram8(m, FV_PARTY_LEAD); setRam8(m, FV_OBJ_PRIO + x, p6e); setRam8(m, FV_OBJ_PRIO + 1 + x, p6f);
  x = ram8(m, FV_PARTY_MEMBER2); setRam8(m, FV_OBJ_PRIO + x, p6f); setRam8(m, FV_OBJ_PRIO + 1 + x, p6f);
  x = ram8(m, FV_PARTY_MEMBER3); setRam8(m, FV_OBJ_PRIO + x, p6f); setRam8(m, FV_OBJ_PRIO + 1 + x, p6f);
}
// The $7E image (64 KB); with CtSceneMemGlb, the globals page ($7F0000, 0x200). The battle transfer (the host,
// C0/1770-18D6) and battle.c operate on them directly. NULL-safe: the overworld holds a NULL scene.
uint8_t* CtSceneMem7E(CtScene* sc) { return sc ? sc->mem->s : NULL; }
// C0/56D4 again, as C0/0304's tail runs it after a battle: the script image back at $7F:2000 (the battle entry's
// C0/0918 stashed the object page $0920-$1DFF there). The same bytes CtSceneCreateIn wrote; what lies past the
// script keeps the stash, as the cartridge's decompression leaves it.
void CtSceneScriptImage(CtScene* sc) {
  if (!sc || !sc->raw || sc->rawLen <= 0) return;
  uint8_t* img = (uint8_t*)sc->mem + FV_SCRIPT_IMAGE;
  memcpy(img, sc->raw, (size_t)(sc->rawLen < 0xE000 ? sc->rawLen : 0xE000));
}

static int vmSoundPostMem(Mem* mem, int blen, int startLine) {   // the `JSL $C7:0004` the six sound ops end with
  // CT_SNDTRACE=1: liveness for the VM's six sound ops, printed before the sink runs (the teardown below zeroes
  // $1E00). Reports whether a sink is installed (ct.exe installs none, and the ops are then inert).
  { static int tr = -1; if (tr < 0) { const char* e = getenv("CT_SNDTRACE"); tr = (e && *e) ? 1 : 0; }
    if (tr) { const uint8_t* m = mem->s + BR_SOUND_CMD; const uint8_t* L = mem->s + MR_FIELD_LOCATION;
              fprintf(stderr, "[snd] blen=%-4d rawloc=%-3d cmd=%02X p1=%02X p2=%02X p3=%02X sink=%d\n",
                      blen, L[0] | (L[1] << 8), m[0], m[1], m[2], m[3], gSoundSink.post ? 1 : 0); } }
  int rr = -1;
  // The look-ahead's copy (CtSceneHdmaAheadFrame): the SPC is the host's, so the JSL is neither posted nor priced. A staged
  // command stops the copy's pass after this visit; the teardown below is the routine's own.
  if (gAheadSpec) { if (mem->s[BR_SOUND_CMD]) gAheadStop = 1; setRam8(mem, BR_SOUND_CMD, 0x00); return -1; }
  if (gLoadPostOn && gSoundSink.post && mem->s[BR_SOUND_CMD]) {      // the load's last JSLs: queued for its last frame (above)
    if (gLoadPostN < 32) { gLoadPostCyc[gLoadPostN] = g_ctLzSpriteCycles - LOAD_POST_HEAD * gLoadPostObjsLeft - LOAD_POST_TAIL_FIXED;
                           memcpy(gLoadPost[gLoadPostN++], mem->s + BR_SOUND_CMD, 4); }
    // The JSL itself runs later, but the script goes on now, and what it stages next finds the mailbox as the JSL left
    // it: a song command's C7/0A39-0A51 store the song's record into $1E02 / $1E03 (`LDA $C7241E,X / STA $02`, `LDA
    // $C7241D,X / AND #0F / STA $03`), and a sound op that follows (`LDA #18 / STA $1E00`, its id and pan) writes
    // neither $1E03, so its fourth byte is the song's (leg 29, loc 071's arrival: `10 1B FF 07`, then `18 FF 80 07`).
    { uint8_t rb[2];
      if (gSoundSink.songBytes && gSoundSink.songBytes(gSoundSink.ctx, mem->s, rb)) { setRam8(mem, BR_SOUND_CMD + 2, rb[0]); setRam8(mem, BR_SOUND_CMD + 3, rb[1]); } }
    setRam8(mem, BR_SOUND_CMD, 0x00);
    return startLine;                                          // nothing crossed here: the load's black prices it
  }
  if (gSoundSink.post) { CtSoundAt at = { startLine, 0 }; rr = gSoundSink.post(gSoundSink.ctx, mem->s, &at); }
  // ...and the callee's teardown: C7/0150's one exit C7/0192-0194 `STZ $00` (D = $1E00) is reached from every path,
  // so $7E1E00 is zero after the JSL. Through w8: a raw stage-and-clear would drop the byte out of the write mask.
  // audio_commands.md.
  setRam8(mem, BR_SOUND_CMD, 0x00);            // C7/0192-0194
  return rr;
}
int CtSceneLoadPostsFlush(CtScene* sc, int count) {    // the next `count` queued JSLs (gLoadPost; < 0 = all), in order, each with
  int n = gLoadPostN, k0 = gLoadPostDone;              //   its mailbox
  if (count >= 0 && k0 + count < n) n = k0 + count;
  gLoadPostDone = n;
  if (gLoadPostDone >= gLoadPostN) gLoadPostN = gLoadPostDone = 0;
  if (!sc) return -1;
  // ...and priced like every other JSL, each from the line the one before it returned on (vmSoundPostAcc). A song an
  // init script plays is uploaded inside the load with the NMI off, so the load's black lasts as long as the upload.
  int ln = 12, fr = 0, seen = 0;
  for (int k = k0; k < n; k++) {
    for (int b = 3; b >= 0; b--) setRam8(sc->mem, BR_SOUND_CMD + (uint32_t)b, gLoadPost[k][b]);
    seen |= vmSoundPostAcc(sc->mem, sc->blen, &ln, &fr);
  }
  return seen ? fr * 1024 + ln : -1;
}
uint8_t* CtSceneMemGlb(CtScene* sc) { return sc->mem->g; }
uint8_t* CtSceneMemLoc(CtScene* sc) { return sc->mem->l; }

void CtSceneFree(CtScene* sc) {
  if (!sc) return;
  if (sc->ownMem) free(sc->mem);      // a host-owned image outlives the scene
  free(sc->raw); free(sc);
}
