// ct_vm.c -- the scene-script (event) VM: init and per-frame execution of the location scripts, the
// location load's memory init, and the op handlers. assets/script.py (run_func) is the Python reference VM.
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>   // offsetof: the CtWram layout assert
#include <stdlib.h>
#include <math.h>
#include "field_ops.h"
#include "timing_rule.h"
#include "move.h"
#include "ct_vm.h"
#include "ct_need.h"
#include "field_vm.h"
#include "battle_ram.h"
#include "player.h"      // CT_PAD_*: the decoded pad word's bits
#include "field_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "ct_vm_frame.h"
#include "ct_vm_mover.h"
#include "collision.h"   // the solid test's counters
#include "ct_vm_wram.h"
#include "ct_vm_objload.h"
#include "ct_vm_follow.h"
#include "ct_vm_window.h"
#include "bank7f_ram.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "hdma_table.h"     // FD/C2C1, the field's HDMA table builder (CtHdmaTableBuild)
#include "lz.h"
#include "field_cost.h"     // ct_vm_op_cycles: the load's object pass, op by op
#include "tables/ct_regroup.h"          // baked ROM battle-RETURN regroup script templates (tools/_gen_regroup.py)
#define CTPI 3.14159265358979323846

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
static int gLoadPostMode = 0, gLoadPostOn = 0, gLoadPostN = 0, gLoadPostDone = 0;
static uint8_t gLoadPost[32][4];
static long gLoadPostCyc[32];
// The walk's legs that the ROM runs AFTER a queued JSL though the host counts them in the load's total: the heads and
// tails of the objects the init runner has still to visit (C0/58ED-5924, 460 each: field_cost.c's `objects`), and the
// constant instructions from the runner's end to C0/2848 (C0/5924's BRL, C0/56C8-56D3, C0/28AA: 2160, the remainder of
// the cartridge's C0/9DC3 -> C0/2848 over the walked C0/9DC3 and C2/8004 on route legs 47 and 63).
static int gLoadPostObjsLeft = 0;
#define LOAD_POST_HEAD 460L
#define LOAD_POST_TAIL_FIXED 2160L
void CtSceneLoadPostsMode(int on) { gLoadPostMode = on ? 1 : 0; }
int  CtSceneLoadPostsPending(void) { return gLoadPostN - gLoadPostDone; }
long CtSceneLoadPostCycles(int k) { k += gLoadPostDone; return (k >= 0 && k < gLoadPostN) ? gLoadPostCyc[k] : -1; }
static void palSweepB0E6(CtScene* sc);                      // fwd (needs CtScene too)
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
static const char *gEnvTrace, *gEnvTraceAll, *gEnvRaceMv;
static int gEnvTraceObj, gEnvTraceAllObj;
static void dbgFlags(void) {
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
static uint32_t gSlotSeen[64];
static int gSlotSeenN;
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
static int gAheadStop;   // ...and it met a JSL C7:0004 it cannot price (the host's SPC): the pass is taken as far as that visit
int gHdmaBuilt;                                  // the tables in $7F are a builder's (CtScenePubCounter)
static int gIrqBeforeFlip; // the line-211 IRQ came before this tick's FD/C2C1 (a song's JSL came back after it)
int CtSceneIrqBeforeFlip(void) { return gIrqBeforeFlip; }
static int gFfFadeBegan;   // this tick's pass took op 0xFF's first `DEC $19` (a static: CtScene's layout is the .state's)
void CtHdmaTableBuild(uint8_t* wram128) {
  if (!wram128) return;
  if (!gRomImg || CtHdmaBuildNative(wram128, gRomImg, gRomImgLen) != 0) wram128[FR_HDMA_BUILD_FLAGS] ^= 0x01;
  else gHdmaBuilt = 1;
}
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

static int g_initLastOp = -1;   // C0/5906 TXY: the offset of the last op the init runner dispatched (C0/56CB's Y)
// A script op wrote the lead's words $1800/$1880 at run time (8B C0/4B74, 8C C0/4BC3, 8D C0/4C31 / 4C3D): counted, so the
// host's copy of his position (the host's px / py) follows the ROM's only storage before its next step.
// The lead's step not yet in his words: C0/881E leaves it in $1D32 / $1D33 and C0/A810 adds it after the event pass, so all
// that runs between, a pass parked in a song's upload for frames included, reads $1800 / $1880,X without it.
static int g_leadHeld /* his object + 1; 0 = none */; static double g_leadHeldX, g_leadHeldY;
static int g_leadPlaceSeq = 0;
int CtSceneLeadPlaceSeq(void) { return g_leadPlaceSeq; }
// The object pass's CPU time: while a location load runs its scripts' init (C0/5709) and obj0's slot 1 (C0/595C), every
// op is priced as the ROM runs it (CT_VM_DISPATCH + field_cost.c ct_vm_op_cycles) into g_ctLzSpriteCycles. gOpCostWhy
// names the first op priced on a path the walk does not decide. The host turns pricing on (CtSceneLoadOpsPriced).
// field_load_cost.md.
static int gOpCostOn = 0, gOpCostMode = 0;
void CtSceneLoadOpsPriced(int on) { gOpCostMode = on ? 1 : 0; }
static const char* gOpCostWhy = NULL;
static long gOpCostSum = 0; static int gOpCostN = 0;   // (the ops' share and count, for CT_LOADCOST)
static void vmOpCost(Mem* m, const uint8_t* B, int blen, int addr, int obj) {
  if (!gOpCostOn || !gRomImg) return;
  long c = CT_VM_DISPATCH + ct_vm_op_cycles(gRomImg, gRomImgLen, m->s, B, blen, addr, obj, &gOpCostWhy);
  g_ctLzSpriteCycles += c; gOpCostSum += c; gOpCostN++;
  if (getenv("CT_OPCOST_TRACE")) fprintf(stderr, "opcost obj%d @%04X op %02X %ld\n", obj, addr, B[addr], c);
}
const char* CtSceneLoadCostWhy(void) { return gOpCostWhy; }
long CtSceneLoadOpCycles(int* n) { if (n) *n = gOpCostN; return gOpCostSum; }
// The init pass (C0/58ED): runs object `obj`'s function at `start`, updating the actor states. Stops at the
// end-of-walk ops (00, AF, B0, B2).
static void runFunc(const uint8_t* B, int blen, int hdr, int obj, int nobj, int start, Mem* mem,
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
static int ssPushAddr(const CtSS* s) { return s->addr; }
// Per-frame, transient, outside the struct: the debug savestate writes CtScene raw, so its layout must not move.
uint8_t g_ranB0[64];                   // op 0xB0 / 0xAF dispatched in this frame's pass (C0/3002 ran)
uint8_t g_landedB0[64];                // this frame's visit ended on a B0 it did not dispatch (no conga)
// The followers, as the ROM finds them: the party slots $0199 / $019B (the object * 2; bit 7 = empty), slot 1
// first and slot 2 only when slot 1 is filled (C0/345F / 34E2 for op DA, C0/0355 / 036D for the battle return).
// The object init (C0/426A) and the party ops (D4, C0/394E) keep the bytes in WRAM. Not the move mode: a member
// who has left the party keeps it. Returns the count, the objects in fol[].
static int ctPartyFollowers(CtScene* sc, int fol[2]) {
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
static void ctSetDc(CtScene* sc, int obj, int v) {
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

static int fpPtr(CtScene* sc, int obj, int fn) {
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

// (the live side of the move ops, whose body is vm_ops_move.c's CtVmMoverFamily: ct_vm_mover.c)

// ---- The lead's step ticket (C0/3040 arms it; a later `STZ $1A01,X` in the same pass drops it) ----
// The ROM moves the lead in C0/A810's integrate (AB06-AB3F), after the event pass. The host moves him before
// the tick, hands the step's origin here (CtSceneLeadStepFrom), and the integrate leg takes it back when no ticket
// stands (vmLeadStepAtA810). Statics, not CtScene members (a member breaks every --loadstate .state).
// call_wait_latch_preempt.md.
int g_leadTk = -1;                  // -1 = the lead's 3040 arm has not run this pass, 1 = armed, 0 = dropped
// The party trail in the runner's order (ctFolInline): the lead's push ran at the end of his visit this pass, and the
// followers whose A26B / A2CE ran at the end of their own (their velocity, for C0/A810's integrate after the pass).
int g_folPushed; uint8_t g_folInl[64];
// An op 0xDA ring reset (C0/347D) made in a visit after the lead's B0: in the ROM the lead's push (3040 -> 9E29) has run by
// then -- the lead is the queue's head (C0/5A31-5A3D) -- so the cursors take the pushed head. This port pushes after the
// runner (CtSceneUpdateFollowers), which re-applies the reset behind its push.
int g_daRingPend = 0;
// ...and the follower side of the same order: a follower's conga (C0/A26B / A2CE) runs inside its own B0 visit, so a
// follower below the DA's object reads the cursors and the ring as they stood BEFORE the reset. CtSceneUpdateFollowers
// puts the pre-reset bytes back for a follower below g_daObj and re-applies the reset behind it. party_follower_ring.md.
int g_daObj = -1;                   // the object whose op 0xDA reset the ring in this pass (-1: none)
uint8_t g_daPreAC, g_daPreAD;       // $01AC / $01AD before the reset
int g_daSaveIdx = -1; uint8_t g_daSave[3];   // the entry the reset zeroed ($7F0C00/0D00/0F00 at the head)
// The ring reset, op 0xDA's C0/347D-3496 and op 0xD9's C0/327D-3296 (vm_ops_party.c's ctVmPartyClear: both cursors := the head $AB,
// and the head's entry zeroed in the velX / pre-adjust-X / shape rows), is the shared body's; this is its bookkeeping, run
// just before it (CtVmPartyHooks.ringReset). The pass's first reset is recorded for the followers below `obj` (g_daObj);
// the head includes this frame's push when the lead's B0 came first (g_daRingPend). party_follower_ring.md.
static void ctRingNote(Mem* m, int obj) {
  unsigned hd = ram8(m, FV_RING_HEAD) & 0xFF;
  if (g_daObj < 0) {                                  // the first reset of the pass: what a follower below it saw
    g_daObj = obj; g_daPreAC = ram8(m, MR_FIELD_FOLLOW_RING_CURSOR); g_daPreAD = ram8(m, MR_FIELD_FOLLOW_RING_CURSOR + 1);
    g_daSaveIdx = (int)hd;
    g_daSave[0] = ram8(m, FV_RING_VEL_X + hd); g_daSave[1] = ram8(m, FV_RING_PREADJ_X + hd); g_daSave[2] = ram8(m, FV_RING_SHAPE + hd);
  }
  if (g_leadTk != -1 && !g_folPushed) g_daRingPend = 1;   // (a push already made: this reset took its head)
}
static int g_leadDefer, g_leadDeferTick; static double g_leadDeferX, g_leadDeferY;   // a busy lead's step (below)
static int g_leadFromOk, g_leadFromTick; static double g_leadFromX, g_leadFromY;
int gVmTick;                        // trace timestamps (and the step origin's frame)
// Every caller installs a function or program on the object (its IP moves). On the lead that also means his next visit
// runs it, not his op B0, so no 3040 arm: until his B0 arms again the locked-control step has no ticket (CtSceneLeadInstalled).
static int g_leadInstalled, g_leadFromLocked;
static void vmTicketStop(CtScene* sc, int o) {   // `STZ $1A80,X / STZ $1A01,X` on another object's op
  sc->hasTask[o] = 0; setRam8(sc->mem, FV_OBJ_LEG_ARMED + (uint32_t)o * 2, 0); vmTicketSet(sc->mem, o, 0);
  if (o == sc->playerObj && g_leadTk == 1) g_leadTk = 0;
  if (o == sc->playerObj) g_leadInstalled = 1;
}
int CtSceneLeadInstalled(const CtScene* sc) { (void)sc; return g_leadInstalled; }
// Ops 0xD9 / 0xDA run vm_ops_party.c's CtVmPartyWalkFamily on WRAM. This runner keeps the scheduler in C, so the party slots'
// priority ($1C00,X: the completion test C0/329A-32B6 reads it) is published before the body, and a slot's IP ($1180,X:
// C0/32E3 pushes it onto $7F0580,X) as its release starts (`claim`); after each release the hook mirrors the scheduler
// (the IP the body parked in $1180, the pushed return slot, priority 0, the cadence shadow, the ticket), and the walk
// programs' destination bytes ($7F3728 / 3748 / 3768 +0/+1/+3) go to the runner's private script copy.
typedef struct { CtScene* sc; int obj, op; } VmPartyCtx;
static void vmPartyRing(void* c) { VmPartyCtx* x = (VmPartyCtx*)c; ctRingNote(x->sc->mem, x->obj); }
static void vmPartyClaim(void* c, int xr) {
  VmPartyCtx* x = (VmPartyCtx*)c; CtScene* sc = x->sc; uint8_t* r = sc->mem->s;
  if ((xr & 1) || xr / 2 >= sc->nobj) return;
  CtSS* ps = &sc->st[xr / 2]; int a = ssPushAddr(ps);
  r[FV_OBJ_LEVEL + xr] = (uint8_t)ps->prio;
  if (a >= 0) { r[FV_OBJ_IP + xr] = (uint8_t)(a + sc->header); r[FV_OBJ_IP + 1 + xr] = (uint8_t)((a + sc->header) >> 8); }
}
static void vmPartyRelease(void* c, int x8) {
  VmPartyCtx* x = (VmPartyCtx*)c; CtScene* sc = x->sc; int o = x8 >> 1;
  if ((x8 & 1) || o >= sc->nobj) return;
  CtSS* fs = &sc->st[o];
  if (fs->addr >= 0) fs->ret[fs->prio] = ssPushAddr(fs);          // 32E8 STA $7F0580,X: the current IP
  fs->addr = (ram8(sc->mem, FV_OBJ_IP + (uint32_t)x8) | (ram8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)x8) << 8)) - sc->header;   // 32F1
  fs->prio = 0;                                                     // 32F6 STA $1C00,X
  ctSetDc(sc, o, 0);                                                // 3301 STZ $1001,X
  fs->nm = 0;                                                       // (the call latch $7F0980 survives: 32C8 does not touch it)
  vmTicketStop(sc, o);                                              // 32FB STZ $1A80,X / 32FE STZ $1A01,X
  sc->vecMove[o] = 0;
  // 0xD9's walk is a new move: the conga's handover must not clear it again
  if (x->op == FOP_WALK_PARTY_TO_TILES) sc->folRoamPrev[o] = 0;
}
static int vmPartyWalkOp(CtScene* sc, CtSS* s, const uint8_t* B, int addr, int obj) {
  Mem* m = sc->mem; uint8_t* r = m->s; int hdr = sc->header;
  for (int k = 0; k < 3; k++) {                                     // the slots $0197 / $0199 / $019B
    int v = r[FV_PARTY_LEAD + 2 * k];
    if (!(v & 0x81) && v / 2 < sc->nobj) r[FV_OBJ_LEVEL + v] = (uint8_t)sc->st[v / 2].prio;
  }
  VmPartyCtx cx = { sc, obj, B[addr] };
  CtVmPartyHooks hk = { vmPartyRing, vmPartyClaim, vmPartyRelease, &cx };
  CtHRet h; h.ip = addr + hdr; h.carry = 0; h.ok = 0;
  int ctl = r[FR_PLAYER_CONTROL];
  CtVmPartyWalkFamily(r, B - hdr, addr + hdr, &hk, &h);
  if (ctl && !r[FR_PLAYER_CONTROL]) sc->explore = 0;                           // 32C8 STZ $1F
  if (B[addr] == FOP_WALK_PARTY_TO_TILES)
    for (int k = 0; k < 3; k++)
      for (int q = 0; q < 4; q++) if (q != 2)
        sc->raw[SCRIPT_AT(FV_WALK_PROGRAM_TILE) + 0x20 * k + q] = r[FV_WALK_PROGRAM_TILE + 0x20 * k + q];
  s->addr = h.ip - hdr;
  return h.carry ? 0 : 1;
}
void CtSceneLeadStepFrom(CtScene* sc, double x, double y) {
  (void)sc; g_leadFromOk = 1; g_leadFromTick = gVmTick; g_leadFromX = x; g_leadFromY = y;   // this frame's, the tick to come
  g_leadFromLocked = 0;
  if (!g_leadHeld) { g_leadHeld = sc->playerObj + 1; g_leadHeldX = x; g_leadHeldY = y; }   // (the stepped place follows: CtSceneSetActorPosF)
}
// The same origin for the step C0/881E makes with $011F = 0 (the host's locked path, the conveyor's momentum): its B0 visit is
// read from the last pass (CtSceneActorAtB0, CtSceneLeadInstalled), and only a drop later in this pass takes it back.
void CtSceneLeadStepFromLocked(CtScene* sc, double x, double y) { CtSceneLeadStepFrom(sc, x, y); g_leadFromLocked = 1; }
// The busy lead's step: what moves the lead is his op B0 (C0/3040 `STA $1A01,X` / 9E29), wherever in the pass his visit
// reaches it. The host does not move a lead whose own function is running (the host's leadBusy); it hands the step's
// destination here.
// Likewise the host's C0/9E84 of a frame whose lead was not on his B0: the B0 visit he returns onto (C0/3002 -> 3040 ->
// 9E29 -> 9E84) selects his animation from the intent C0/881E published this frame. playthrough_leg_ledger.md (leg 107).
static int g_leadAnimPend, g_leadAnimPendTick;
// Whether this tick's frame runs C0/00A7's leg (C0/881E among it): set by CtSceneTick before its event pass. The align
// loop of the $0117 bit-5 service (C0/1781 `JSR 885A / JSR 00BF`) runs the pass with no 881E, so op B0's lead visit
// there reads the intent the last 881E left in $1D2C/$1D2D. field_tile_copy_e5.md.
static int g_vmBodyLeg = 1;
void CtSceneLeadAnimPend(CtScene* sc) { (void)sc; g_leadAnimPend = 1; g_leadAnimPendTick = gVmTick; }
// The host's C0/9E84 of a frame whose lead was on his B0 when it ran is that pass's one run of the arm. Every other
// visit runs it: C0/3040 -> 9E29 -> 9E84 has no gate but `$0138` / `$1100`. This holds only where a host runs the player
// layer (the host marks each frame it reads C0/881E's gate); without one (--vmdiff) the B0 runs 9E84 on the gate the VM
// reads itself. playthrough_leg_ledger.md (leg 54).
static int g_leadAnimRanTick = -2, g_leadHostTick = -2, g_leadHostGateOff;
void CtSceneLeadAnimRan(CtScene* sc) { (void)sc; g_leadAnimRanTick = gVmTick; }
void CtSceneLeadHostLive(CtScene* sc, int gateOff) { (void)sc; g_leadHostTick = gVmTick; g_leadHostGateOff = gateOff; }
void CtSceneLeadDeferStep(CtScene* sc, double x, double y) {
  (void)sc; g_leadDefer = 1; g_leadDeferTick = gVmTick; g_leadDeferX = x; g_leadDeferY = y;
}
static int g_leadTakenTick = -1;           // the tick that took the lead's step back
int CtSceneLeadStepDropped(const CtScene* sc) { (void)sc; return g_leadTakenTick == gVmTick; }
// C0/A810 for the lead's host step, at the integrate leg. unarmed (-1): his op B0 did not run this pass, so $1A01 is 0
// and AB06's BEQ skips him; taken back before the party trail (no 9E29, no ring push). dropped (0): an invoke after his
// B0 zeroed $1A01 (vmTicketStop); taken back after the trail (9E29 pushed). call_wait_latch_preempt.md.
static void vmLeadStepAtA810(CtScene* sc, int dropped) {
  if (sc->playerObj < 0 || sc->playerObj >= sc->nobj) return;
  if (g_leadHeld) { const int o = g_leadHeld - 1; g_leadHeld = 0; CtSceneSetActorPosF(sc, o, g_leadHeldX, g_leadHeldY); }   // C0/A810 integrates
  if (g_leadTk != (dropped ? 0 : -1) || !g_leadFromOk || g_leadFromTick != gVmTick - 1) return;
  if (!dropped && g_leadFromLocked) return;        // the locked-control step: only an invoke's drop takes it back (below)
  CtSceneSetActorPosF(sc, sc->playerObj, g_leadFromX, g_leadFromY); g_leadTakenTick = gVmTick; g_leadFromOk = 0;
}
static void reqOp(CtScene* sc, int target, int function, int priority) {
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


// The scene-entry sweep, C0/B0E6 -> C0/B127; not the per-frame pass (A88D): its box differs on three terms and it admits
// class 8. On a pass (B16D-B18F) it makes the per-frame pass's rising edge for the object, then C0/AB45, A9CD, CAD9,
// B1B2, EA42, and the sweep ends `BRL C0/B271`. It needs the camera and the placed objects (C0/286C's 2881, after the
// load C0/56B0). objpal_allocator.md sec. 8.
static void palSweepB0E6(CtScene* sc) {
  Mem* m = sc->mem;
  int c3 = m->s[FR_CAM_LEFT] - 4; if (c3 < 0) c3 = 0;                 // B12E-B138
  int c4 = (m->s[FR_CAM_RIGHT] + 4) & 0xFF;                            // B13A-B140 (8-bit ADC, wraps)
  int c5 = (m->s[FR_CAM_TOP] & 0x80) ? 0 : m->s[FR_CAM_TOP];             // B142-B149 (BPL, no -2)
  int c6 = (m->s[FR_CAM_BOTTOM] + 5) & 0xFF;                            // B14B-B151
  for (int o = 0; o < sc->nobj; o++) {
    uint32_t X = WRAM_AT((uint32_t)o * 2);
    int cls = r8(m, X + FV_OBJ_STATE);
    if (cls & 0x80) continue;                                    // B0F6
    if (cls == 7) continue;                                      // B0FA (class 8 is admitted)
    int vis = r8(m, X + FV_OBJ_VISIBLE);
    if (vis == 0 || (vis & 0x80)) continue;                      // B12A / B12C
    // B155 `LDA $1801,X / ASL A` and B161 `LDA $1881,X / ASL A`: the tile bytes, not a position. An object the
    // script has not placed yet carries the load fill's $FF here (C0/571A).
    int tx = (r8(m, X + MR_FIELD_OBJ_X + 1) << 1) & 0xFF;       // B155-B158
    int ty = (r8(m, X + MR_FIELD_OBJ_Y + 1) << 1) & 0xFF;       // B161-B164
    int inBox = !(tx < c3 || tx >= c4 || ty < c5 || ty >= c6);   // B159-B16B -> B190, nothing
    { static int pt = -1; if (pt < 0) { const char* e = getenv("CT_PALTRACE"); pt = (e && *e) ? 1 : 0; }
      if (pt) fprintf(stderr, "[palsweep] obj%d cls=%02X vis=%02X tile=(%02X,%02X) box=[%02X,%02X)x[%02X,%02X) -> %s\n",
                      o, cls, vis, tx, ty, c3, c4, c5, c6, inBox ? "admit" : "reject"); }
    if (!inBox) continue;
    if (!legsOn()) { w8(m, X + FV_OBJ_ACTIVE, 0x80); palAlloc7170(m, o); continue; }   // B175 / B188 (the legs off)
    uint8_t* R = m->s; int idx = o * 2;
    R[FR_CURRENT_OBJECT] = (uint8_t)idx;                         // B0F1 STX $6D (D = $0100)
    w8(m, X + FV_OBJ_DRAW_PREV, 0x80); w8(m, X + FV_OBJ_DRAW_NEXT, 0x80);   // B16F / B172
    w8(m, X + FV_OBJ_ACTIVE, 0x80);                              // B175
    w8(m, X + FV_OBJ_ANIM_PHASE, 0x00); w8(m, X + FV_OBJ_ANIM_TIMER, 0x00);   // B17A / B17D
    w8(m, X + MR_FIELD_OBJ_STAGED_PASSES, 0x00);                 // B180
    w8(m, X + FV_OBJ_FRAME, 0xFF);                               // B185
    palAlloc7170(m, o);                                          // B188 JSR C0/7170
    CtObjSlotAlloc(R, idx);                                      // B18B JSR C0/6F9A
    CtObjScreenPos(R, idx);                                      // B101 JSR C0/AB45
    CtObjListLink(R, idx);                                       // B104 JSR C0/A9CD
    R[FV_ANIM_UPLOAD_CURSOR] = 0;                                // B107 STZ $79
    for (int k = 0; k < 64 && CtAnimDrainVisit(R, gRomImg, (int)gRomImgLen, idx); k++) {}   // B109-B10C (BCS ->B109)
    CtAnimUploadFlush(R, NULL);                                  // B111 JSR C0/B1B2
    CtArenaFreeRun(R, idx);                                      // B117 JSR C0/EA42
  }
  if (legsOn()) CtAnimDrawPass(m->s, NULL);                      // B124 BRL C0/B271
}
void CtScenePalSweepEntry(CtScene* sc) { if (sc) palSweepB0E6(sc); }
// C0/B262, in C0/286C after the sweep (289B JSR C0/B262): `LDA #E0 / STA $0701 / $0705 / $0709 / $070D` -- OAM entries
// 0-3 off the screen. The field's draw pass never writes them; the overworld's (C2/0DD3) and a fight's do. oam.md (THE
// LOAD HIDES ENTRIES 0-3).
void CtSceneOamHideLow(CtScene* sc) {
  if (!sc) return;
  uint8_t* r = sc->mem->s;
  r[WR_OAM_SHADOW + 1] = r[WR_OAM_SHADOW + 5] = r[WR_OAM_SHADOW + 9] = r[WR_OAM_SHADOW + 13] = 0xE0;
}
// The menu's reload runs C0/286C whole: after the camera (C0/0A50) and the OBJ slots (C0/6F79), `2875 JSR C0/7155`,
// `2878 JSR C0/E935`, `287B JSR C0/B204`, `287E JSR C0/A7E9` and `2881 JSR C0/B0E6`, whose sweep relinks every object in
// the camera's box in index order, with no party tail. field_draw_list_order.md sec. 4.
void CtSceneMenuReloadObjects(CtScene* sc) {
  if (!sc) return;
  uint8_t* r = sc->mem->s;
  memset(r + FR_OBJPAL_SLOT_OWNER, 0x80, 8);                     // C0/7155
  CtObjSceneInit(r, sc->nobj);                                   // C0/6F79 (again: the host's) / E935 / B204 / A7E9
  palSweepB0E6(sc);                                              // C0/B0E6
  CtSceneOamHideLow(sc);                                         // C0/289B JSR C0/B262
}

// Op 0xB0 / 0xAF's hooks (CtVmPlayerCtlFamily). The lead's arm, C0/3040-3054 ($1100,X = 0, $0138 = 0): C0/9E29's head
// C0/9E84 on this runner's lead-step bookkeeping (the host moved the lead before the pass), the step ticket g_leadTk, and
// the touch probe on the host's latch (CtSceneSetTouchHit): 3054's JSR C0/3154 pre-empts the touched object. The push
// (9E3F) is ctFolInline's, at the end of this visit.
typedef struct { CtScene* sc; int obj; } VmPcCtlCtx;
static void vmPcCtlLead(void* c, int idx) {
  VmPcCtlCtx* x = (VmPcCtlCtx*)c; CtScene* sc = x->sc; int obj = x->obj; (void)idx;
    int leadDefer = obj == sc->playerObj && g_leadDefer && g_leadDeferTick == gVmTick - 1;
    int leadPend = !leadDefer && obj == sc->playerObj && g_leadAnimPend && g_leadAnimPendTick == gVmTick - 1;
    if (gRomImg && gRomImgLen >= 0x10000
        && !(obj == sc->playerObj && g_leadAnimRanTick == gVmTick - 1)
        && (g_leadHostTick == gVmTick - 1 || leadDefer || leadPend || ram8(sc->mem, FR_DECISION_STATE) != 0 || ram8(sc->mem, FR_PLAYER_CONTROL) == 0)) {
      if (!leadDefer && !leadPend && g_vmBodyLeg             // C0/882F / 8831 STZ $2C / $2D, on a frame that ran 881E with its gate shut
          && (g_leadHostTick == gVmTick - 1 ? g_leadHostGateOff : (ram8(sc->mem, FR_DECISION_STATE) != 0 || ram8(sc->mem, FR_PLAYER_CONTROL) == 0))) {
        setRam8(sc->mem, FV_LEAD_PREADJ_X, 0); setRam8(sc->mem, FV_LEAD_PREADJ_X + 1, 0);
      }
      uint32_t X = (uint32_t)obj * 2;
      uint8_t was = sc->mem->s[FV_OBJ_ANIM_MODE + X], wasF = sc->mem->s[FV_OBJ_ANIM_PHASE + X];
      CtPlayerAnimSelect(sc->mem->s, gRomImg, (int)gRomImgLen, (int)X);     // C0/3047 JSR C0/9E29 -> JSR C0/9E84
      if (sc->mem->s[FV_OBJ_ANIM_MODE + X] != was || sc->mem->s[FV_OBJ_ANIM_PHASE + X] != wasF) {   // the C mirrors follow the bytes
        ctAnimSyncActor(&sc->actors[obj], sc->mem->s, (int)X); sc->actors[obj].animGen++;
      }
      if (leadDefer || leadPend) sc->actors[obj].facing = sc->mem->s[FV_OBJ_FACING + X] & 3;  // 9E84's $1600 store
    }
    if (leadPend) g_leadAnimPend = 0;
    if (leadDefer) {                                         // the step, as the host would have taken it (CtSceneLeadStepFrom)
      g_leadDefer = 0;
      g_leadFromOk = 1; g_leadFromTick = gVmTick - 1; g_leadFromX = vmPosX(sc, obj); g_leadFromY = vmPosY(sc, obj);
      g_leadHeld = obj + 1; CtSceneSetActorPosF(sc, obj, g_leadDeferX, g_leadDeferY);
    }
    if (obj == sc->playerObj)
      g_leadTk = 1, g_leadInstalled = 0;                     // 3040 LDA #01 / STA $1A01,X: the lead's step armed
    if (sc->touchHit >= 0 && sc->touchHit < sc->nobj) {     // 304C-3054, the lead's arm only
      // The latch is not consumed: `$01EB` keeps the scan's verdict until C0/881E's head writes 80 again, and that head
      // does not run while the camera aligns for a tile copy (`$0138` != 0, C0/1781's loop calls C0/885A), so the last free
      // frame's hit stands for C0/3054. The host writes the latch whenever its C0/881E runs (CtSceneSetTouchHit).
      // playthrough_leg_ledger.md (leg 55).
      CtSceneTouch(sc, sc->touchHit);
    }
}
// A follower's arm ($1100,X = 1 / 2: C0/A26B / A2CE) ran in the body: the C copies follow the bytes it wrote -- the
// visiting object's animation and facing (9ED1 / 9F20 / 9F6F), and the member's velocity ($1900 / $1980 at $99 / $9B),
// which C0/A810's integrate after the pass applies (CtSceneUpdateFollowers, g_folInl).
static void vmPcCtlFollower(void* c, int idx, int member, int adv, int gap) {
  VmPcCtlCtx* x = (VmPcCtlCtx*)c; CtScene* sc = x->sc; uint8_t* w = sc->mem->s; int obj = x->obj;
  int slot = w[member == 1 ? FV_PARTY_MEMBER2 : FV_PARTY_MEMBER3], yo = slot / 2;
  ctAnimSyncActor(&sc->actors[obj], w, idx); sc->actors[obj].facing = w[FV_OBJ_FACING + idx] & 3;
  if (!(slot & 1) && yo < sc->nobj && yo < 64) {
    if (yo != obj) { ctAnimSyncActor(&sc->actors[yo], w, slot); sc->actors[yo].facing = w[FV_OBJ_FACING + slot] & 3; }
    g_folInl[yo] = 1;
  }
  if (getenv("CT_FOLDBG")) {
    int cur = w[FV_RING_HEAD + member];
    fprintf(stderr, "[fol] f%d obj%d m%d cur=%02X head=%02X gap=%02X adv=%d v=(%02X,%02X) pre=(%02X,%02X) shape=%02X 1600=%02X 1680=%02X 1681=%02X 1601=%02X 0138=%02X\n",
            gVmTick, obj, member, cur, w[FV_RING_HEAD], gap, adv, w[FV_OBJ_VEL_X + slot], w[FV_OBJ_VEL_Y + slot],
            r8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_X) + cur), r8(sc->mem, (int)WRAM_AT(FV_RING_PREADJ_Y) + cur), r8(sc->mem, (int)WRAM_AT(FV_RING_SHAPE) + cur),
            w[FV_OBJ_FACING + idx], w[FV_OBJ_ANIM_MODE + idx], w[FV_OBJ_ANIM_PHASE + idx], w[FV_OBJ_ANIM_TIMER + idx], w[FV_CAMERA_ALIGN_BUSY]);
  }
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
static int step(CtScene* sc, int obj) {            // 1 = yield, 0 = continue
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
static int g_carrySong = -1;
void CtSceneSetCarrySong(int song) { g_carrySong = song; }
static int g_loadSongPrice = -1;   // the last scene load's C0/1B8B JSL, as the sink priced it (frames << 10 | end line)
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

// (the WRAM bridge for the lockstep oracle differential (--vmdiff) and the write-mask compare: ct_vm_bridge.c)

// (the field camera and the layers' scroll: ct_vm_camera.c)

// (the frame's services around the tick: the box machine C0/1F87, the $0117 bit 5 copy service, C0/21E1's entry 0C, the exit commit: ct_vm_frame.c)

#define SND_TAIL_LINES 61   // the tick's tail after the runner, in lines (see CtScene.sndPostResumeFreeze)
// The rule's infinitely fast CPU (CT_ORACLE_NMION_HOLD / CT_ORACLE_IFAST; see CLAUDE.md, the zelda3 model; audio.c
// CtAudioRuleOn is the sink's side): a sound op's JSL costs the frames its SPC needs from where the NMI left the beam,
// and the CPU work around it is free, so the tail rule above (a real-time CPU's overrun) does not apply.
static int g_vmRuleIfast = -1;
void CtSceneSetRuleIfast(int on) { g_vmRuleIfast = on ? 1 : 0; }
static int vmRuleIfast(void) {
  return g_vmRuleIfast < 0 ? fieldRuleIfast() : g_vmRuleIfast;
}
// C0/21E1's entries that run inside the pass and return to it (0B and 0C, with frame loops of their own, are the tick's).
static void ct21E1Entry(CtScene* sc, int st39) {
  if (st39 == 1 || st39 == 2) ctIrisFrame(sc);
  else if (st39 == 4 || st39 == 5) ctColCircleFrame(sc);
  else if (st39 >= 7 && st39 <= 0x0A) ctFixedCircleFrame(sc);
  else if (st39 == 6 || st39 == 0x0E) ctLineFrame(sc);
  else ctWipeFrame(sc);
}

// One tick of the room, as its steps pass it on: the legs of the main loop this frame has (CtSceneXferFrame), whether a
// song's wait parks it, and the runner's queue.
typedef struct VmTick {
  int head, body, parked, e0cHold;   // (the head C0/0097-00A4; the body C0/00A7-00B4; a wait holds the loop; C0/264F runs)
  int sndResuming;                   // the frame a song's `JSL C7/0004` returns: the runner goes on from that visit
  uint8_t elig[64], order[64]; int nq;   // who runs this frame, in which order, how many
} VmTick;
// The song-upload freeze, decided first (the sndWait fields; song_load_freeze.md sec. 6). While the main
// loop is parked inside `JSL $C7:0004` only the NMI's work happens (the upload flush below, the fade
// counter's INIDISP, the deferred copies); no main-loop leg runs: not the camera, the $0117 drain or the
// scheduler.
static void vmTickSongFreeze(CtScene* sc, VmTick* tk) {
  sc->sndFrozenTick = 0;
  if (sc->sndPostResumeFreeze) { sc->sndPostResumeFreeze = 0; sc->sndFrozenTick = 1; }   // the tail overran: no tick this window
  else if (sc->sndWait > 0) {
    if (--sc->sndWait > 0) sc->sndFrozenTick = 1;
    else { tk->sndResuming = 1; sc->rasterLine = sc->sndEndLine;
           // (under the rule's infinitely fast CPU the tick's tail after the JSL costs no beam and never overruns
           // the NMI; the frames lost are the JSL's own, vmRuleIfast)
           sc->sndPostResumeFreeze = !vmRuleIfast() && (sc->sndEndLine + SND_TAIL_LINES >= 225);
           if (sc->sndResumeN > 0) sc->st[sc->sndResumeObj].addr = sc->sndSavedAddr; }   // the JSL returned: the visit ends, the ip commits
  } else sc->rasterLine = sc->loadFadeIn ? 228 : 12;   // the runner's start line on the early queue (measured with `--hookpc 3C43`)
  // ...and in C0/2848's ramp the runner follows C0/EC60's wait with only `INC $19` and C0/881E before it, so under the rule
  // it begins where that wait left the beam: MEASURED, route leg 00's ramp into loc 000, the song op's JSL (C0/3C43) on
  // line 228 (`--hookpc C03C43`), and the attract's ramp after the title the same.
  sc->sndPosted = 0; sc->sndFreezeFrames = 0;
}

// The head's fades, C0/0C76. 0 = the room is left.
// Op 0xE0 fade-change drain (C0/0C8A): while $0117 bit 7 is latched, DEC $0119 once per frame; at 0 or negative
// commit (CtSceneExitCommit) and raise locChange. It reads the $0117 of the frame's head (C0/0C76 runs before
// C0/881E, whose C0/9D24 stages a positional exit): CtSceneHeadLatch. field_op_e0_fadechange.md.
static int vmTickFades(CtScene* sc, const VmTick* tk) {
  const int head = tk->head, parked = tk->parked;
  uint8_t d117 = sc->head117Set ? sc->head117 : (uint8_t)ram8(sc->mem, FR_TRANSFER_REQ);
  sc->head117Set = 0;
  if (!parked && !sc->loadFadeIn && head && (d117 & 0x80)) {
    int fc = ram8(sc->mem, FR_INIDISP_SHADOW);
    if (fc != 0 && !(fc & 0x80)) {
      // 0C97 DEC $19, and sc->bright with it (it stands for $0119's low nibble, which the NMI's C0/EC4E shows
      // this frame).
      setRam8(sc->mem, FR_INIDISP_SHADOW, fc - 1);
      sc->bright = (fc - 1) & 0x0F;
    } else {
      CtSceneExitCommit(sc);
      return 0;                                            // the main loop is left (see CtSceneExitCommit)
    }
  }
  // The armed fade, C0/0C76 -> C0/1F24, once per main-loop frame, gated on $0118 bit 1: $0119's low nibble steps
  // toward $011B every $011C + 1 frames ($011D the countdown); at the target 1F55 clears the bit. Part of C0/0C76, so
  // it waits out the $0117 bit 5 service with the head. field_load_fade_in.md.
  if (head && !parked && !sc->loadFadeIn && (ram8(sc->mem, FR_ACK_FADE_FLAGS) & 0x02)) {
    sc->bright = ram8(sc->mem, FR_INIDISP_SHADOW) & 0x0F;                       // 1F24 LDA $19 / AND #0F: the byte, whoever wrote it
    int cur = sc->bright, tg = ram8(sc->mem, FV_BRIGHT_FADE_TARGET);
    if (cur == tg) setRam8(sc->mem, FR_ACK_FADE_FLAGS, ram8(sc->mem, FR_ACK_FADE_FLAGS) & ~0x02);   // 1F2A -> 1F55
    else if (ram8(sc->mem, FV_BRIGHT_FADE_COUNTDOWN)) setRam8(sc->mem, FV_BRIGHT_FADE_COUNTDOWN, ram8(sc->mem, FV_BRIGHT_FADE_COUNTDOWN) - 1);   // 1F30/1F42 -> DEC
    else {
      setRam8(sc->mem, FV_BRIGHT_FADE_COUNTDOWN, ram8(sc->mem, FV_BRIGHT_FADE_RATE));   // 1F35/1F47
      if (cur < tg) sc->bright++;                                              // 1F3D INC $19
      else if (--sc->bright == 0) setRam8(sc->mem, FR_ACK_FADE_FLAGS, ram8(sc->mem, FR_ACK_FADE_FLAGS) & ~0x02);   // 1F4D-1F57
      setRam8(sc->mem, FR_INIDISP_SHADOW, (uint8_t)sc->bright);                // (the byte they step)
    }
  }
  // C0/0C81 `LDA $18 / BIT #08 / BEQ / JSR C0/1F5A`: the colour-math fade op 0xF1's transition arm requests (3D3D).
  // COLDATA's shadow $0121 steps toward $0122 every $0123 + 1 frames ($0124 the countdown); on reaching it 1F82
  // clears bit 3, the bit op 0xF3 waits on. field_quad_window.md.
  if (head && !parked && !sc->loadFadeIn && (ram8(sc->mem, FR_ACK_FADE_FLAGS) & 0x08)) {
    uint8_t c21 = ram8(sc->mem, FR_COLDATA_SHADOW), c22 = ram8(sc->mem, FV_COLDATA_TARGET);
    if (c21 == c22) setRam8(sc->mem, FR_ACK_FADE_FLAGS, ram8(sc->mem, FR_ACK_FADE_FLAGS) & ~0x08);   // 1F5E -> 1F82
    else if (ram8(sc->mem, FV_COLDATA_FADE_COUNTDOWN)) setRam8(sc->mem, FV_COLDATA_FADE_COUNTDOWN, ram8(sc->mem, FV_COLDATA_FADE_COUNTDOWN) - 1);   // 1F62/1F72 -> DEC $24
    else {
      setRam8(sc->mem, FV_COLDATA_FADE_COUNTDOWN, ram8(sc->mem, FV_COLDATA_FADE_RATE));   // 1F69/1F79
      setRam8(sc->mem, FR_COLDATA_SHADOW, (uint8_t)(c21 < c22 ? c21 + 1 : c21 - 1));   // 1F6F INC $21 / 1F7F DEC $21
    }
  }
  return 1;
}

// The window effects. 0 = the frame ends inside one.
// C0/00B1 JSR C0/21E1, before the pass, on $0139 (table C0/21EE): 1 / 2 the iris (C0/220E / 2269), 3 the wipe
// (C0/22D8), 4 / 5 the colour circle (C0/232A / 238A), 6 / 0E the quad window (C0/2409 / 23E2), 7-0A the fixed
// circles (C0/2514 / 2589), 0B = C0/260E -> $C3 entry 5, 0C = C0/264F (106 frames), 0D the bare RTS C0/2329.
// field_iris_window.md.
static int vmTickWindowFx(CtScene* sc, const VmTick* tk) {
  const int body = tk->body, parked = tk->parked;
  if (tk->e0cHold) {
    if (!ctEntry0CFrame(sc)) { sc->sndFrozenTick = 1; return 0; }             // still inside C0/264F: nothing else runs
    CtVmCaption274D(sc->mem->s, gRomImg, (int)gRomImgLen);                   // its RTS: C0/00B4 JSR C0/274D, then C0/00BF
  }
  if (!parked && !sc->loadFadeIn && body) {
    int st39 = ram8(sc->mem, FR_WINDOW_FX_STATE);
    if (st39 == 0x0C) { ctEntry0CBegin(sc); sc->sndFrozenTick = 1; return 0; }   // C0/264F: the frame ends in its first wait
    if (st39 == 0x0B && !sc->seqHas) {
      // 260E-2625: BG1's tilemap rebuilt at the camera into $7E:C800 (C0/75E9), re-origined (C0/74D4) and, `$46 = 1`,
      // uploaded by the NMI to BG1's word $1D7C (C0/EADC); the vortex's setup reads that buffer.
      // sequence_table.md sec. 17.
      ctXferBuild(sc->mem->s, 0);                                            // 2617 JSR C0/75E9
      ctXferReorigin(sc, 0);                                                 // 261B JSR C0/74D4
      ctXferUpload(sc->mem->s, FR_TILEMAP_VRAM_ADDR);                                      // (2625 C0/EC60: the NMI's $46 = 1 arm)
      setRam8(sc->mem, FR_NMI_TILEMAP_JOB, 0x01);                            // 2621 LDA #01 / STA $46 (D = $0100)
      // (263D `LDA #80 / STA $00010F` comes after the waits: the host writes it on the last one, the host e5FieldWaits)
      sc->seqReq = 0x85; sc->seqHas = 1;                                     // 2649 LDA #85 / JML C3:0000
    }
    ct21E1Entry(sc, st39);
    // C0/00B4 JSR C0/274D: the caption requests in $0154 bits 2/3/4 and, with none of them, bit 5's C0/2758: a chest's box
    // closed (`$29 = 0D`) when its tile $015D/$015E (the host's probe, C0/1E52) leaves the camera (room_caption.c CtVmCaption274D).
    CtVmCaption274D(sc->mem->s, gRomImg, (int)gRomImgLen);
  }
  return 1;
}

// Frame routine C0/00BF: queue build (C0/59D9), then run (C0/5A46). Pass 1: every live object's cadence ($1001)
// counts down, idle ones too; on expiry it reloads from $1000 and the object is enqueued. The queue is fixed here.
// frame_wiring.md.
static void vmTickQueue(CtScene* sc, VmTick* tk) {
  const int sndResuming = tk->sndResuming; uint8_t *elig = tk->elig, *order = tk->order;
  if (sndResuming) memcpy(elig, sc->sndElig, sizeof tk->elig); else   // the resume frame runs the queue the JSL interrupted
  for (int n = 0; n < sc->nobj && n < 64; n++) {
    elig[n] = 0;
    // C0/59EC `LDA $00,X / BMI ->59F8`: the pause bit is the only test before the countdown. A killed object (op
    // 0x0A, $1100 = 80) is the C0/5A06 skip below, after the DEC, so its count still drains to 0. The battle's
    // dead mark is this pause bit (C0/07F6).
    if (sc->actors[n].cadPause) continue;         // $1000 bit 7 (op 0x0B): cadence frozen until 0x0C
    CtSS* s = &sc->st[n];
    // C0/59F0-59F6: read the countdown $1001,X; run if it is already zero (an expired object that could not be
    // enqueued retries every frame), else decrement and run if that reached zero. So an object re-armed
    // mid-visit by op 0x87 lands on the new period.
    uint8_t cd = (uint8_t)ram8(sc->mem, FV_OBJ_SCHED_COUNTDOWN + (uint32_t)n * 2);
    if (cd != 0) {
      ctSetDc(sc, n, cd - 1);                      // C0/59F4 DEC $1001,X
      if (s->dc != 0) continue;                    // C0/59F6 BEQ -> the enqueue arms
    }
    // C0/5A06 `LDA $1100,X / BMI ->59F8`: a move mode with bit 7 (removed, or a PC not in the party) is skipped after
    // the DEC. frame_wiring.md.
    if (vmMode(sc, n) & 0x80) continue;
    ctSetDc(sc, n, sc->actors[n].moveAnim > 0 ? sc->actors[n].moveAnim : 1);  /* 5A1F/5A2B/5A40 reload from $1000; 0 -> 1 (C0/42D7) */
    elig[n] = 1;     // enqueued on cadence expiry whatever its prio/addr: an idle object activated
                     // by an earlier object in pass 2 runs its new function this frame.
  }
  // Pass 2 (runner): the queue from its head (C0/5A66 `LDA $74`, links `$1080,X`). C0/5A01 prepends the object whose
  // move mode is 0, the lead PC (5A3B / 5A3D); every other is appended at the tail $0175 (5A11-5A1B). So the lead
  // runs first and the rest in ascending order. frame_wiring.md.
  int nq = 0;
  if (sndResuming) { memcpy(order, sc->sndOrder, sizeof tk->order); nq = sc->sndNq; }
  else {
    int heads = 0;
    for (int n = 0; n < sc->nobj && n < 64; n++) if (elig[n] && vmMode(sc, n) == 0) heads++;
    int h = heads, t = heads;
    for (int n = 0; n < sc->nobj && n < 64; n++) {
      if (!elig[n]) continue;
      if (vmMode(sc, n) == 0) order[--h] = (uint8_t)n;             // 5A31-5A3D: prepend (a later one lands in front)
      else order[t++] = (uint8_t)n;                              // 5A11-5A1B: append
    }
    nq = t;
  }
  tk->nq = nq;
}

// CT_VMTRACE=<object>: the scheduler's view of one object, a line a frame.
static void vmTickTrace(const CtScene* sc, const uint8_t* elig) {
  { static int trObj = -2; if (trObj == -2) { const char* e = getenv("CT_VMTRACE"); trObj = e ? atoi(e) : -1; }
    if (trObj >= 0 && trObj < sc->nobj) {              // DEBUG (CT_VMTRACE=obj): per-frame scheduler view of one object
      const CtSS* ts = &sc->st[trObj];
      fprintf(stderr, "[vmtrace t%d obj%d loc=%d] addr=%04X prio=%d dc=%d elig=%d dead=%d cadP=%d mode=%02X op=%02X l9=%02X%02X l10=%02X%02X\n",
              gVmTick, trObj, sc->mem->s[MR_FIELD_LOCATION] | (sc->mem->s[MR_FIELD_LOCATION + 1] << 8),
              ts->addr & 0xFFFF, ts->prio, ts->dc, elig[trObj], sc->actors[trObj].dead,
              sc->actors[trObj].cadPause, vmMode(sc, trObj),
              (ts->addr >= 0 && ts->addr < sc->blen) ? sc->body[ts->addr] : 0xEE,
              sc->mem->l[0x13], sc->mem->l[0x12], sc->mem->l[0x15], sc->mem->l[0x14]); } }
}

// The runner, C0/5A46: each queued object's visit. 0 = the tick ends inside it (a reboot, a song's wait).
static int vmTickRun(CtScene* sc, VmTick* tk) {
  const int sndResuming = tk->sndResuming, nq = tk->nq; const uint8_t *elig = tk->elig, *order = tk->order;
  if (!sndResuming) g_leadTk = -1;                      // no B0 visit of the lead yet in this pass (a resumed one had it)
  if (!sndResuming) { g_daRingPend = 0; g_daObj = -1; g_daSaveIdx = -1; }
  if (!sndResuming) { memset(g_ranB0, 0, sizeof g_ranB0); memset(g_landedB0, 0, sizeof g_landedB0); }   // a resumed
  if (!sndResuming) { g_folPushed = 0; memset(g_folInl, 0, sizeof g_folInl); }
                                                                // pass keeps what its first half dispatched
  for (int qi = sndResuming ? sc->sndResumeN : 0; qi < nq; qi++) {   // no cut: C0/5A5D on the fixed virtual beam
    int n = order[qi];
    CtSS* s = &sc->st[n];
    // Idle (never activated): nothing to run. A killed one still runs: C0/5A66-5A8B pops the queue head with no
    // look at $1100, so an object killed earlier this frame keeps the visit it was queued for.
    if (s->addr < 0) continue;
    // The per-visit op budget, C0/5A93: $67 = $0168 (C0/0BCA `LDA #05 / STA $68`, its only writer), one spent per
    // dispatch that returns carry set (5AB6 `DEC $67`), control-flow ops included. field_tick.md.
    for (int k = 0; k < 5; k++)
      if (step(sc, n)) break;
    if (n < 64) g_landedB0[n] = !g_ranB0[n] && s->addr >= 0 && s->addr < sc->blen && sc->body[s->addr] == FOP_PC_CONTROLLER;
    ctFolInline(sc, n);                                 // the PCs' op B0 (C0/3002): the push / A26B / A2CE in this visit
    // C0/5ABC-5ABF `REP #20 / TXA / LDX $6D / STA $1180,X`: the runner writes the object's script pointer back
    // to WRAM at the end of every visit (C0/59AB is the same store on the autorun path), so a saved state carries
    // it. $1180,X is little-endian. A waiting call (op 0x04/0x07) is parked on its own op (61A4 `TYX / CLC`).
    if (s->addr >= 0) { uint32_t ipw = (uint32_t)(s->addr + CTW_IPOFF(sc));   // (an object its op 00 idled keeps
      setRam8(sc->mem, FV_OBJ_IP + (uint32_t)n * 2, ipw & 0xFF);               //   that 00 there: vmSchedOp)
      setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)n * 2, (ipw >> 8) & 0xFF); }
    if (sc->rebootReq) return 0;                          // op 0xDF/0xE1 never returned to the runner (C0/3B71)
    if (gAheadStop) return 0;                             // (the look-ahead's copy met a sound JSL: CtSceneHdmaAheadFrame)
    if (sc->sndPosted) {                                // this visit's JSL $C7:0004 was priced
      sc->sndPosted = 0;
      if (sc->sndFreezeFrames > 0) {                    // frames lost: suspend here, resume on the return frame
        sc->sndWait = sc->sndFreezeFrames; sc->sndResumeN = qi + 1; sc->sndResumeObj = n;
        sc->sndEndLine = sc->rasterLine; memcpy(sc->sndElig, elig, sizeof tk->elig);
        memcpy(sc->sndOrder, order, sizeof tk->order); sc->sndNq = nq;
        sc->sndSavedAddr = s->addr; s->addr = sc->sndOpAddr;   // the ip commits when the visit ends, on the return frame
        { uint32_t ipw = (uint32_t)(s->addr + CTW_IPOFF(sc));  // ...so the $1180,X mirror commits it too
          setRam8(sc->mem, FV_OBJ_IP + (uint32_t)n * 2, ipw & 0xFF);
          setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)n * 2, (ipw >> 8) & 0xFF); }
        sc->sndFrozenTick = 1; return 0;
      }
      if (!vmRuleIfast() && sc->rasterLine + SND_TAIL_LINES >= 225) sc->sndPostResumeFreeze = 1;   // same frame, but the tail will overrun the NMI
    }
  }
  return 1;
}

// C0/A810's object loop is unconditional (A819); mode 7 goes to A86B `JSR C0/A947`, the only writer of a mode-7
// object's activation latch $0F00,X: A88D's camera-window test without the clamps. From obj1: obj0's slot is
// aliased with the draw list (C0/A9C1). field_trigger_latch_a947.md.
static void vmTickTriggers(CtScene* sc) {
  for (int n = 1; n < sc->nobj; n++) {
    if (vmMode(sc, n) != 7 || !sc->actors[n].hasPos) continue;
    int c3 = (sc->mem->s[FR_CAM_LEFT] - 4) & 0xFF, c4 = (sc->mem->s[FR_CAM_RIGHT] + 4) & 0xFF;
    int c5 = sc->mem->s[FR_CAM_TOP] & 0xFF,       c6 = (sc->mem->s[FR_CAM_BOTTOM] + 5) & 0xFF;
    int tx = (vmTileByte(vmPosX(sc, n)) * 2) & 0xFF;     // A966 LDA $1801,X / ASL A: the tile, doubled
    int ty = (vmTileByte(vmPosY(sc, n)) * 2) & 0xFF;     // A972 LDA $1881,X / ASL A
    // A947's four compares are signed (A96A-A97C, BMI/BPL on the 8-bit difference) and unclamped, unlike A88D's
    // unsigned BCC/BCS over saturated edges (A8A3-A8E3); `$1D0A - 4` wrapping to 0xFC still works.
    // field_trigger_latch_a947.md.
    #define CT_S8(v) ((int)(int8_t)(uint8_t)(v))
    int in = CT_S8(tx - c3) >= 0 && CT_S8(tx - c4) < 0 && CT_S8(ty - c5) >= 0 && CT_S8(ty - c6) < 0;
    #undef CT_S8
    setRam8(sc->mem, FV_OBJ_ACTIVE + (uint32_t)n * 2, in ? 0x80 : 0x00);
  }
}

// The movers' step: every object whose ticket stands moves by its velocity.
static void vmTickMove(CtScene* sc) {
  for (int n = 0; n < sc->nobj; n++) {               // run_tasks: integrate movement (ROM C0/AA07)
    const uint8_t* ob = sc->mem->s + n * 2;
    int tk = ob[FV_OBJ_STEP_TICKET];                 // AA11 / AB06 LDA $1A01,X / BEQ
    // (a PC whose op 0xB0 armed the ticket this pass takes his step in C: the countdown below)
    int go = tk && !(n < 64 && g_ranB0[n] && ob[FV_OBJ_STATE] < 3) && (sc->actors[n].hasPos || (n < 64 && gUnplMover[n]));
    CtVmMoveTrace(sc, n, 0xFF, 0, go ? "INTEG" : "skip");
    if (go) {
      double nfx = vmPosX(sc, n) + (int8_t)ob[FV_OBJ_VEL_X] / 16.0, nfy = vmPosY(sc, n) + (int8_t)ob[FV_OBJ_VEL_Y] / 16.0;
      // The tile the step would move into, as the BYTE the ROM's clamp carries into (vmTileByte): AA7E-AAC3 add the
      // velocity to the position's low byte and a carry or borrow holds the axis. field_tick.md.
      int ntx = vmTileByte(nfx), nty = vmTileByte(nfy);
      // Per-frame dispatch C0/A819 on the move mode $1100,X: < 3 -> C0/AAFD (plain add, never reads $7F0B00); 3..6 ->
      // C0/AA07 (the $7F0B00 clamp/free lifecycle); 8 (A822) skipped; 7 (A826) -> C0/A947 only. No per-frame map test:
      // that is C0/ACFD's, once per op-move visit. frame_wiring.md.
      int st = vmMode(sc, n);
      if (st == 8) continue;                           // A822
      if (st == 7) continue;                           // A826 -> A86B: handled by the pass above,
                                                       //   which runs whether or not there is a ticket
      { uint32_t X2 = (uint32_t)n * 2;
        if (ram8(sc->mem, FV_OBJ_ARC_ARMED + X2)) {
          // C0/AAC7: both integrators open with `LDA $1B80,X / BEQ` (AA09 in AA07, AAFF in AAFD) and take this arm when
          // it is set (op 0x7A's jump). The ticket counts down, X += the 16-bit $1900, the 8-bit $1980 takes $1B81 with
          // its carry into $1981 (the gravity), and Y += the 16-bit $1980. Done on the bytes.
          int wx = ram16(sc->mem, MR_FIELD_OBJ_X + X2), wy = ram16(sc->mem, MR_FIELD_OBJ_Y + X2);
          vmTicketSet(sc->mem, n, tk - 1);                                             // AACD DEC A / STA $1A01,X
          wx = (wx + ram16(sc->mem, FV_OBJ_VEL_X + X2)) & 0xFFFF;                      // AAD1-AADA (16-bit)
          int yf = ram8(sc->mem, FV_OBJ_VEL_Y + X2) + ram8(sc->mem, FV_OBJ_ARC_GRAVITY + X2);   // AADF-AAE3
          if (yf > 0xFF) setRam8(sc->mem, FV_OBJ_VEL_Y + 1 + X2, ram8(sc->mem, FV_OBJ_VEL_Y + 1 + X2) + 1);   // AAE6 BCC / AAE8 INC $1981,X
          setRam8(sc->mem, FV_OBJ_VEL_Y + X2, yf & 0xFF);                              // AAEB
          wy = (wy + ram16(sc->mem, FV_OBJ_VEL_Y + X2)) & 0xFFFF;                      // AAEE-AAF7 (16-bit)
          setRam16(sc->mem, MR_FIELD_OBJ_X + X2, wx); setRam16(sc->mem, MR_FIELD_OBJ_Y + X2, wy);
          continue;
        } }
      if (st < 3) {                                    // C0/AAFD smooth add: advance both axes unconditionally
        vmPosSetX(sc, n, nfx); vmPosSetY(sc, n, nfy);
        vmTicketSet(sc->mem, n, tk - 1);               // AB0C DEC A / AB0D STA $1A01,X
        continue;
      }
      // C0/AA07 lifecycle (AA1B-AA27, as move.c): the latch $7F0B00,X.
      int b = (int8_t)ob[FV_OBJ_STEP_FREE], clamp;
      if (b == 0) clamp = 1;                           // AA1F: == 0 -> per-axis tile-edge clamp this frame
      else { if (b > 0) setRam8(sc->mem, FV_OBJ_STEP_FREE + (uint32_t)n * 2, 0); clamp = 0; }   // AA23: > 0 -> clear to 0, free; < 0 -> leave, free
      if (clamp) {                                     // the clamp is per axis (aa07Axis X then Y):
        int xc = (ntx != vmTileByte(vmPosX(sc, n)));       // a crossing axis is held and kills the ticket
        int yc = (nty != vmTileByte(vmPosY(sc, n)));       // ($1A01 := 0); the non-crossing axis still advances
        if (xc || yc) {                                // this same frame
          if (!xc) vmPosSetX(sc, n, nfx);                     // X did not cross -> advance X
          if (!yc) vmPosSetY(sc, n, nfy);                     // Y did not cross -> advance Y
          vmTicketSet(sc->mem, n, 0);                  // either crossing zeroes the ticket (1-tile pause):
          continue;                                    //   AA90 / AAA0 / AAB5 / AAC3 STZ $1A01,X
        }
      }
      vmPosSetX(sc, n, nfx); vmPosSetY(sc, n, nfy);                // free (mode >= 3, b != 0) or no crossing: advance both
      vmTicketSet(sc->mem, n, tk - 1);                 // AA17 DEC A / AA18 STA $1A01,X
    }
  }
}

// ---- $0F00 activation pass (C0/A810 + C0/A88D) ----
// $0F00,X is the per-frame camera-window activation latch (the scans C0/1CFC and C0/9923 skip a 0), a pure function
// of $1100,X, $1A81,X and the saturated window $C3-$C6 around the camera. field_trigger_latch_a947.md.
static void vmTickActivate(CtScene* sc) {
  {
    Mem* m = sc->mem;
    int c3 = m->s[FR_CAM_LEFT] - 4; if (c3 < 0) c3 = 0;              // A89F + A8A3 clamp
    int c4 = m->s[FR_CAM_RIGHT] + 4; if (c4 > 0xFF) c4 = 0xFF;        // A8AB + A8AF clamp
    int c5 = m->s[FR_CAM_TOP] - 2; if (c5 < 0) c5 = 0;              // A8B7 + A8BB clamp
    int c6 = m->s[FR_CAM_BOTTOM] + 5; if (c6 > 0xFF) c6 = 0xFF;        // A8C3 + A8C7 clamp
    for (int o = 0; o < sc->nobj; o++) {
      uint32_t X = WRAM_AT((uint32_t)o * 2);
      int cls = r8(m, X + FV_OBJ_STATE);
      if (cls == 7 || cls == 8) continue;                       // A824/A828: this pass never writes them
      int vis = r8(m, X + FV_OBJ_VISIBLE);
      int live = !(cls & 0x80) && vis != 0 && !(vis & 0x80);
      // A89B-A8C9 store the four window edges into the direct page ($C3-$C6, D = $0100), 8-bit each, for every
      // object that clears the two gates (A88F and A894 branch to A910 before the stores). C0/B788's emit
      // overwrites $C3/$C5 as words, so the frame ends on the last emit's values; with the legs off no emit
      // runs, so these are written only with the legs on.
      if (live && legsOn()) {                                   // == cleared both gates (see `live` above)
        setRam8(m, TMP_ACTIVE_LEFT, (uint8_t)c3); setRam8(m, TMP_ACTIVE_RIGHT, (uint8_t)c4);   // A8A5 / A8B1
        setRam8(m, TMP_ACTIVE_TOP, (uint8_t)c5); setRam8(m, TMP_ACTIVE_BOTTOM, (uint8_t)c6);   // A8BD / A8C9
      }
      if (live) {
        int tx = (r8(m, X + MR_FIELD_OBJ_X + 1) << 1) & 0xFF;   // A8D0: LDA $1801,X / ASL A (8-bit): the tile
        int ty = (r8(m, X + MR_FIELD_OBJ_Y + 1) << 1) & 0xFF;   // A8DC: LDA $1881,X / ASL A    byte
        live = (tx >= c3 && tx < c4 && ty >= c5 && ty < c6);    // A8D1-A8E3: BCC/BCS out
      }
      // Palette edges. C0/A88D has two exits, chosen by reading this latch before overwriting it: A8E5
      // `LDA $0F00,X / BMI ->A90E` skips assign when already active, so assign is the rising edge (A905, the
      // only caller of C0/7170 here); A910 `LDA $0F00,X / BPL ->A934` skips release when already inactive, so
      // release is the falling edge at A91B.
      int prev = r8(m, X + FV_OBJ_ACTIVE);
      uint8_t* R = m->s;                                        // the flat 128 KB image the legs index
      uint32_t idx = (uint32_t)o * 2;                           // every per-object table is obj*2 strided
      if (!legsOn()) {                                          // legs off: the latch + palette edges only
        w8(m, X + FV_OBJ_ACTIVE, live ? 0x80 : 0x00);           // A8F2 / A916 (STZ $0F00,X)
        if (live && !(prev & 0x80))      palAlloc7170(m, o);    // A8E5 rising  -> A905
        else if (!live && (prev & 0x80)) palRelease734C(m, o);  // A910 falling -> A91B
        continue;
      }
      if (live) {
        // A8E5 `LDA $0F00,X / BMI ->A90E`: the previous latch is the edge detector, so this block is the
        // rising edge's one-shot and A90E's `SEC / RTS` is the "already active" arm.
        if (!(prev & 0x80)) {
          w8(m, X + FV_OBJ_DRAW_PREV, 0x80);                    // A8EC  prev-link := none
          w8(m, X + FV_OBJ_DRAW_NEXT, 0x80);                    // A8EF  next-link := none
          w8(m, X + FV_OBJ_ACTIVE, 0x80);                       // A8F2  the latch itself
          w8(m, X + FV_OBJ_ANIM_PHASE, 0x00);                   // A8F7  anim phase
          w8(m, X + FV_OBJ_ANIM_TIMER, 0x00);                   // A8FA  anim timer
          w8(m, X + MR_FIELD_OBJ_STAGED_PASSES, 0x00);          // A8FD  the staging counter C0/B701 reads
          w8(m, X + FV_OBJ_FRAME, 0xFF);                        // A902  the "no frame yet" sentinel C0/CAD9 gates on
          palAlloc7170(m, o);                                   // A905  JSR C0/7170  the OBJ palette allocator
          CtObjSlotAlloc(R, (int)idx);                          // A908  JSR C0/6F9A  the OBJ slot allocator
          CtObjListLink(R, (int)idx);                           // A90B  JSR C0/A9CD  link into the draw list
        }
        // Back in A810, a set carry runs the four legs (A832-A83B, and A878-A881 on the state < 3 arm). The
        // unlink/relink bracket AB45 because the bucket is keyed on the screen Y: the object leaves the bucket
        // of its old $0A80 before AB45 overwrites it, and re-enters on the new one.
        CtAnimTimerTick(R, gRomImg, (int)gRomImgLen, (int)idx);  // A832  JSR C0/C98A
        CtObjListUnlink(R, (int)idx);                            // A835  JSR C0/A98A
        CtObjScreenPos(R, (int)idx);                             // A838  JSR C0/AB45
        CtObjListLink(R, (int)idx);                              // A83B  JSR C0/A9CD
      } else {
        // A910 `LDA $0F00,X / BPL ->A934`: the falling edge. It tears down the arena run, the palette, the OBJ
        // slot and the draw-list link, and (A934, on both arms) forces $7F0B01,X back to 2.
        if (prev & 0x80) {
          w8(m, X + FV_OBJ_ACTIVE, 0x00);                       // A915  STZ $0F00,X
          CtArenaFreeRun(R, (int)idx);                           // A918  JSR C0/EA42 (the whole consecutive run)
          palRelease734C(m, o);                                  // A91B  JSR C0/734C
          CtObjSlotFree(R, (int)idx);                            // A91E  JSR C0/7056
          CtObjListUnlink(R, (int)idx);                          // A921  JSR C0/A98A
          // A924-A932: `LDA $7F0A00,X / BEQ ->A934 / LDA $30 / BNE ->A934 / LDA #0D / STA $29` (DP = $0100).
          if (ram8(m, FV_OBJ_TEXTBOX_LATCH + idx) != 0 && ram8(m, FR_TEXTBOX_POS_REQ) == 0) setRam8(m, MR_FIELD_TEXTBOX_STATE, 0x0D);
        }
        // A934 `LDA $7F0B01,X / BEQ ->A940 / LDA #02 / STA $7F0B01,X`: an off-camera object's blocking-anim busy byte
        // (op 0xAB/0xB7) is forced back to 2. On the flat image: r8/w8 stop at $7F:03FF. frame_wiring.md.
        if (R[FV_OBJ_ANIM_OP_STATE + idx] != 0) R[FV_OBJ_ANIM_OP_STATE + idx] = 0x02;
      }
    }
  }
}

// ---- C0/00D6 `JSR C0/CA76`: the drain, once per frame ----
// Its deadline is the virtual beam (CA88/CA8C against $6B, two visits a pass; obj_anim.c CtAnimDrainPass,
// src/core/room/ct_vbeam.h; anim_drain_cad9.md sec. 16). CT_DRAINQTRACE=1 (+ CT_DRAINQTRACE_ADDR=<hex>:<hexlen>,...) traces it.
static void vmTickDrain(Mem* m) {
  static int qt = -1; if (qt < 0) qt = getenv("CT_DRAINQTRACE") ? 1 : 0;
  char qb[192]; int qn = 0;
  if (qt) { int x = m->s[FV_ANIM_QUEUE_HEAD], n = 0; qn = snprintf(qb, sizeof qb, "drainq loc %03X q[", m->s[MR_FIELD_LOCATION] | (m->s[MR_FIELD_LOCATION + 1] << 8));
            while (!(x & 0x80) && n++ < 64 && qn < 150) { qn += snprintf(qb + qn, sizeof qb - qn, " %d", x / 2); x = m->s[FV_OBJ_ANIM_QUEUE_NEXT + x]; } }
  int dv = CtAnimDrainPass(m->s, gRomImg, (int)gRomImgLen, -1);   // C0/CA76 on the virtual beam
  if (qt) { int x = m->s[FV_ANIM_QUEUE_HEAD], n = 0; const char* al = getenv("CT_DRAINQTRACE_ADDR");
            fprintf(stderr, "%s ] visits %d -> [", qb, dv);
            while (!(x & 0x80) && n++ < 64) { fprintf(stderr, " %d", x / 2); x = m->s[FV_OBJ_ANIM_QUEUE_NEXT + x]; }
            fprintf(stderr, " ]");
            while (al && *al) { char* e; long ad = strtol(al, &e, 16), ln = 1; if (*e == ':') ln = strtol(e + 1, &e, 16);
                                fprintf(stderr, " %04lX=", ad);
                                for (long i = 0; i < ln && ad + i < 0x20000; i++) fprintf(stderr, "%02X", m->s[ad + i]);
                                al = (*e == ',') ? e + 1 : NULL; }
            fprintf(stderr, "\n"); }
}
// The pass that ends the Start pause (C0/190F) ran its C0/0097 when the pause began: the next tick latches no press.
static int gPadLatchDone;
void CtSceneSkipPadLatch(CtScene* sc) { (void)sc; gPadLatchDone = 1; }
void CtSceneTick(CtScene* sc) {
  // An op 0xDF/0xE1 has run: the ROM is spinning inside C0/3B71 until the vblank and then reboots, so no leg of
  // the main loop happens again in this scene (only the NMI, which is the host's).
  if (sc->rebootReq) return;
  if (sc->exitCommitted) { gVmTick++; return; }         // C0/0CC0 left the main loop (CtSceneExitCommit); the frame still counts
  // The $0117 bit 5 service decides which legs of the main loop this frame has (CtSceneXferFrame, the helpers above):
  // `head` = C0/0097-00A4 (the $51 latch, 18D9, 0C76's fades and dispatch), `body` = C0/00A7-00B4 (881E, 1AAC, the box
  // machine 1F87, the wipe 21E1, 274D); the event pass C0/00BF runs in every kind but STYLE.
  int xk = CtSceneXferFrame(sc);
  int nmiTilemap = CtFieldNmiTilemapArm((uint8_t)ram8(sc->mem, FR_NMI_TILEMAP_JOB));   // C0/EAD1 on the $46 the last frame left
  if (sc->xferNmi46) { sc->xferNmi46 = 0; setRam8(sc->mem, FR_NMI_TILEMAP_JOB, 0); }   // C0/EAE4.. STZ $46: the NMI took the upload
  CtVmCaptionNmi(sc->mem->s);                            // C0/EB46-EB77: the caption plane's uploads, one arm an NMI
  if (xk == CT_XF_ENTER) {                               // 1779 LDA #20 / TRB $17 / 177D LDA #01 / STA $38
    setRam8(sc->mem, FR_TRANSFER_REQ, (uint8_t)(ram8(sc->mem, FR_TRANSFER_REQ) & ~0x20));
    setRam8(sc->mem, FV_CAMERA_ALIGN_BUSY, 1);           //   (1781's 885A is this frame's camera tick)
    sc->xfer = 1;
  } else if (xk == CT_XF_ALIGN) sc->xfer = 1;
  VmTick tk; memset(&tk, 0, sizeof tk);
  int head = (xk == CT_XF_NORMAL || xk == CT_XF_ENTER), body = (xk == CT_XF_NORMAL || xk == CT_XF_RESUME);
  g_vmBodyLeg = body;                                    // op B0's lead arm: did 881E run this frame (above)
  // C0/0097, the first instructions of the field frame: `LDA $00F0 / TSB $51 / LDA $00F6 / TSB $50` ($0151, the raw new
  // presses ops 0x3F-0x44 consume, and $0150, the decoded ones, ops 0x3B / 0x3C); only on a main-loop frame. The park: while a script's `JSL $C7:0004` waits inside the runner, or the loop is
  // inside C0/264F, the head (C0/0097, 0C76, 881E, 1F87, 21E1, 274D) does not run again. song_load_freeze.md sec. 9.
  const int e0cHold = gE0CWait != 0;
  const int parked = sc->sndPostResumeFreeze || sc->sndWait > 0 || e0cHold;   // (THE PARK HAS NO HEAD) this tick is lost, or the return's
  tk.head = head; tk.body = body; tk.parked = parked; tk.e0cHold = e0cHold;
  const int latched = gPadLatchDone; gPadLatchDone = 0;
  if (!sc->loadFadeIn && head && !parked && !latched) {
    setRam8(sc->mem, FV_PAD_RAW_EDGE_LATCH, (uint8_t)(ram8(sc->mem, FV_PAD_RAW_EDGE_LATCH) | ram8(sc->mem, MR_PAD_NEW)));   // 009A TSB $51
    setRam8(sc->mem, FV_PAD_DECODED_EDGE_LATCH, (uint8_t)(ram8(sc->mem, FV_PAD_DECODED_EDGE_LATCH) | ram8(sc->mem, FR_PAD_DECODED_NEW)));   // 009F TSB $50
  }
  // The message box machine C0/1F87, in the ROM's frame slot (C0/00AD, after the A handler and before the VM).
  // It lives here because the event ops read its bytes and --vmdiff runs the VM without a field layer. It is a
  // main-loop leg, so the load's fade-in ramp does not run it.
  if (!sc->loadFadeIn && body && !parked) tbMachineTick(sc);

  gVmTick++;
  gIrqBeforeFlip = 0;                            // (this tick's alone, statics: CtScene's layout is the .state's)
  gFfFadeBegan = 0;                              // (op 0xFF's own fade begun by this tick's pass: see the runner's end)
  vmTickSongFreeze(sc, &tk);
  // C0/EB8C, the NMI's upload flush (C0/B1B2 clears $09A0, the gate C0/CA76's prologue tests), at the top of the
  // frame; `vram = NULL` clears the gate without copying. Not after an NMI a style tilemap took (`BRL EC15`).
  // frame_wiring.md.
  if (legsOn() && !nmiTilemap) CtAnimUploadFlush(sc->mem->s, NULL);
  if (xk == CT_XF_STYLE) { ctXferStyleFrame(sc); return; }   // C0/179A's branch: C0/00DE and the NMI, nothing else
  // ...and once per ITERATION: on the frame the JSL returns the iteration goes on from the visit (C0/00C4), with no
  // head: the camera leg C0/00A7 JSR C0/881E and the layers' drift do not step again. song_load_freeze.md.
  if (!sc->sndFrozenTick && !tk.sndResuming && !e0cHold) CtSceneCameraTick(sc);   // (THE RESUMED ITERATION HAS NO HEAD)
  if (!vmTickFades(sc, &tk)) return;                    // the main loop is left (see CtSceneExitCommit)
  if (!vmTickWindowFx(sc, &tk)) return;
  if (sc->sndFrozenTick) return;                        // the song-upload freeze: no queue-build, no runner, no legs
  vmTickQueue(sc, &tk);
  vmTickTrace(sc, tk.elig);
  if (!vmTickRun(sc, &tk)) return;
  // The look-ahead's copy ends with the runner (CtSceneHdmaAheadFrame): what follows -- FD/C2C1, FD/FFF7, C0/A810, the drain,
  // the draw -- writes none of the shared indirect bytes.
  if (gAheadSpec) return;
  // A visit that began op 0xFF's own fade (C0/3FBB, `< $90`) never returns: its loop `3FC1 DEC $19 / JSR C0/881E /
  // JSL FD/FFF7 / JSR C0/EC60` holds the CPU until the jump, so nothing after the runner runs (no FD/C2C1, no `$0153`
  // flip, no drain, no draw), only the loop's FD/FFF7. gate_warp_fd_family.md.
  if (gFfFadeBegan) { ctObjSlotFrame(sc); return; }
  // The party trail, in the ROM's slot: the PCs' op 0xB0 (C0/3002 -> 9E29 / A26B / A2CE), part of the runner above.
  // The lead's step at C0/A810 (AB06 `LDA $1A01,X / BEQ`) stands only on a ticket his B0 armed this pass
  // (vmLeadStepAtA810). party_follower_ring.md.
  vmLeadStepAtA810(sc, 0);
  CtSceneUpdateFollowers(sc);
  vmLeadStepAtA810(sc, 1);
  g_leadFromOk = 0;
  vmTickTriggers(sc);
  vmTickMove(sc);
  // C0/AB06 (AAFD's arm for a PC, $1100,X < 3; AAC7 the same under $1B80): `LDA $1A01,X / BEQ / DEC A / STA $1A01,X`
  // consumes the ticket the PC's op 0xB0 armed this pass (C0/3040 / 3030 / 3020, CtVmPlayerCtlFamily). This runner keeps
  // the PCs' step in C (g_leadTk, g_folInl and the party trail above), so the mover loop above leaves them out and the
  // byte is counted down here, once.
  for (int n = 0; n < sc->nobj && n < 64; n++) {
    uint32_t X2 = (uint32_t)n * 2;
    if (!g_ranB0[n] || sc->mem->s[FV_OBJ_STATE + X2] >= 3) continue;
    if (sc->mem->s[FV_OBJ_STEP_TICKET + X2]) sc->mem->s[FV_OBJ_STEP_TICKET + X2]--;
  }
  if (gWm)                                             // (--vmdiff's write mask: a placed object's position is this VM's, moved or not)
    for (int n = 0; n < sc->nobj; n++)
      if (sc->actors[n].hasPos || (n < 64 && gUnplMover[n]))
        for (uint32_t a = WRAM_AT(MR_FIELD_OBJ_X); a <= WRAM_AT(MR_FIELD_OBJ_Y); a += MR_FIELD_OBJ_Y - MR_FIELD_OBJ_X) w16(sc->mem, a + (uint32_t)n * 2, r16(sc->mem, a + (uint32_t)n * 2));
  dbgFlags();
  if (gEnvRaceMv) { static int last[64]; static int init9; if(!init9){init9=1;for(int o=0;o<64;o++)last[o]=-1;}
    for (int o = 8; o <= 11 && o < sc->nobj; o++) { int s = sc->mem->s[FV_OBJ_SPEED + o * 2];   // TEST: log racer speed changes
      if (s != last[o]) { fprintf(stderr, "RACE f%d obj%d mspd=%02X pos(%d,%d)\n", gVmTick, o, s & 0xFF, (int)vmPosX(sc, o), (int)vmPosY(sc, o)); last[o] = s; } } }
  for (int n = 0; n < sc->nobj; n++)                     // op 0x88 palette rotation: advance the phase
    if (sc->palRot[n].active && ++sc->palRot[n].ctr >= sc->palRot[n].rate) {   // one step every `rate` frames
      sc->palRot[n].ctr = 0;                              // ROM FD/E532 cyclic-shifts span+1 colours
      sc->palRot[n].phase = (sc->palRot[n].phase + 1) % (sc->palRot[n].span + 1);
    }
  // The order is C0/00BF's: 00C4 the runner, 00C7 `JSL FD/C2C1` (builds the HDMA table set `$0153` bit 0 names and
  // flips the bit), 00CD `JSL FD/FFF7`, then 00D3 `JSR C0/A810` (whose A905 `JSR C0/7170` uploads a base palette),
  // 00D6 the drain, 00DB the draw. The NMI's FD/C1EE programs the set the bit names. frame_wiring.md.
  // A sound command's `JSL C7/0004` in the runner that comes back between line 211 and the vblank leaves the field's IRQ
  // (C0/ECCC) ahead of this flip: C0/ECDB read `$0153` as the pass before left it. song_load_freeze.md sec. 12.
  gIrqBeforeFlip = vmRuleIfast() && (sc->sndPosted || tk.sndResuming) && sc->rasterLine >= 211 && sc->rasterLine < 225;
  CtHdmaTableBuild(sc->mem->s);
  // C0/00CD `JSL FD/FFF7` (-> FD/E39C): one frame of the twelve palette-effect records $0520..$05AF (op 0x88's
  // `88 4x` fade to white, `88 5x` scale), writing the CGRAM page $7E:2200 the NMI uploads; the same body the
  // battle's frame service ticks (src/core/room/objslot.c). Also the location's own colour animation, modes 1/2/3/8
  // (records 0-5, FD/E292 at the load), with op 0x88's `88 20` / `88 30` rotations (field_bg_anim.md sec. 3).
  ctObjSlotFrame(sc);
  // (The iris is WRAM: $0139..$013D and the window tables, stepped by C0/21E1 before the pass: ctIrisFrame.)
  vmTickActivate(sc);
  {
    Mem* m = sc->mem;
    // A846-A867, the party re-link tail: member 2 ($0199) then the lead ($0197) are unlinked and relinked when their
    // latch is set. It is the fall-through of A844 alone: when the room's last object is a party member the routine
    // returns at A88C without it. field_draw_list_order.md.
    { static const uint32_t kSlot[2] = { WRAM_AT(FV_PARTY_MEMBER2), WRAM_AT(FV_PARTY_LEAD) };   // A846 then A858, in that order
      const int lastCls = sc->nobj > 0 ? ram8(m, FV_OBJ_STATE + (uint32_t)(sc->nobj - 1) * 2) : 0xFF;
      for (int k = 0; legsOn() && lastCls >= 3 && k < 2; k++) {
        int b = r8(m, kSlot[k]);
        if (b & 0x80) continue;                                  // A848 / A85A  BMI -> skip
        if (ram8(m, FV_OBJ_ACTIVE + (uint32_t)b) == 0) continue;   // A84B / A85D  BEQ -> skip
        CtObjListUnlink(m->s, b); CtObjListLink(m->s, b);         // A852/A855, A864/A867
      } }
    if (legsOn()) vmTickDrain(m);
    // ---- C0/00DB `BRL C0/B271`: the draw pass ----
    // In the same tick because C0/B701, the arena release, is reached only from C0/B309 inside it; without it
    // the four slots are never handed back. See CtAnimDrawPass for what it does and does not port.
    if (legsOn()) CtAnimDrawPass(m->s, NULL);
  }
  ctXferAfterVm(sc);
}

// THE PICTURE'S LIVE BYTES. Every HDMA set's channel 4 reads `$7F:1520-1523` and channel 0 `$7F:14F0-14F3`, the same
// bytes for both sets, and under the rule the next pass writes them before the picture's lines. So the picture takes
// them from the next pass itself: CtSceneTick on a copy of the WRAM and scene, head to the runner's end, without the
// host's pad, VRAM DMA or SPC. field_hdma_tables.md.
static Mem gAheadMem;                 // the copy the next pass ran on
static CtScene gAheadSc;              // (its scene: the pass writes C mirrors too, kept off the live one)
static const uint8_t* gAheadOf;       // the WRAM image gAheadMem was taken from this frame (NULL: none)
size_t CtVmMoveStatics(uint8_t* buf, int save);   // move.c
// This file's state outside the WRAM and the scene that a tick writes (the per-pass latches, the lead's step bookkeeping,
// the counters), saved before the copy's pass and put back after it.
static size_t ctAheadStatics(uint8_t* buf, int save) {
  struct { void* p; size_t n; } v[] = {
#define AV(x) { (void*)&(x), sizeof(x) }
    AV(gLoadPostMode), AV(gLoadPostOn), AV(gLoadPostN), AV(gLoadPostDone), AV(gLoadPost), AV(gLoadPostCyc),
    AV(gLoadPostObjsLeft), AV(g_ctVmItemOps), AV(g_ctVmAnimOps), AV(g_ctVmPartyOps), AV(gWmDropped), AV(gSlotSeen),
    AV(gSlotSeenN), AV(gE0CWait), AV(gHdmaBuilt), AV(gFfFadeBegan), AV(gIrqBeforeFlip), AV(g_initLastOp), AV(g_leadPlaceSeq), AV(gOpCostSum),
    AV(gOpCostN), AV(g_ranB0), AV(g_landedB0), AV(g_solidCalls), AV(g_solidGated), AV(g_solidHits), AV(gUnplMover), AV(g_leadTk),
    AV(g_folPushed), AV(g_folInl), AV(g_daRingPend), AV(g_daObj), AV(g_daPreAC), AV(g_daPreAD),
    AV(g_daSaveIdx), AV(g_daSave), AV(g_leadDefer), AV(g_leadDeferTick), AV(g_leadDeferX), AV(g_leadDeferY),
    AV(g_leadFromOk), AV(g_leadFromTick), AV(g_leadFromX), AV(g_leadFromY), AV(gVmTick), AV(g_leadInstalled),
    AV(g_leadFromLocked), AV(g_leadHeld), AV(g_leadHeldX), AV(g_leadHeldY), AV(g_leadAnimPend), AV(g_leadAnimPendTick), AV(g_vmBodyLeg), AV(g_leadAnimRanTick),
    AV(g_leadHostTick), AV(g_leadHostGateOff), AV(g_leadTakenTick), AV(g_carrySong), AV(g_loadSongPrice), AV(gDrawGraded),
    AV(gDrawTotal), AV(gTbResumeArmed), AV(gObjSlotCalls), AV(g_ctLzSpriteCycles)
#undef AV
  };
  size_t at = 0;
  for (size_t k = 0; k < sizeof v / sizeof v[0]; k++) {
    if (buf) { if (save) memcpy(buf + at, v[k].p, v[k].n); else memcpy(v[k].p, buf + at, v[k].n); }
    at += v[k].n;
  }
  return at;
}
static uint8_t gAheadKeep[4096], *gAheadKeepMv;
// CT_HDMAAHEADTRACE=1: one line per frame whose look-ahead handed a shared byte other than the live one, and one per frame
// whose real next tick left them other than the copy did (a host input the copy did not have, or a sound JSL it stopped at).
static int gAheadTr = -1, gAheadTrN;
// The copy's debug output. A trace switch (any environment name with TRACE in it) prints from inside CtSceneTick, and
// the copy is not the game: its lines would read as work the real pass never did (a wipe line twice, a sound post the
// copy never makes). While a trace is on, stdout and stderr go to the null device for the copy's pass.
#ifdef _WIN32
#include <io.h>
#define CT_DUP _dup
#define CT_DUP2 _dup2
#define CT_CLOSE _close
#define CT_NULLDEV "NUL"
#else
#include <unistd.h>
#define CT_DUP dup
#define CT_DUP2 dup2
#define CT_CLOSE close
#define CT_NULLDEV "/dev/null"
extern char** environ;                                  // (Windows: stdlib.h has it)
#endif
static int gAheadMuteOn = -1, gAheadMuteFd[2] = { -1, -1 };
static FILE* gAheadNull;
static void ctAheadMute(int on) {
  if (gAheadMuteOn < 0) {
    gAheadMuteOn = 0;
    for (char** e = environ; e && *e && !gAheadMuteOn; e++) {
      char name[96]; size_t n = 0;
      while ((*e)[n] && (*e)[n] != '=' && n < sizeof name - 1) { name[n] = (*e)[n]; n++; }
      name[n] = 0;
      if (strstr(name, "TRACE")) gAheadMuteOn = 1;
    }
    if (gAheadMuteOn && !(gAheadNull = fopen(CT_NULLDEV, "w"))) gAheadMuteOn = 0;
  }
  if (!gAheadMuteOn) return;
  fflush(stdout); fflush(stderr);
  if (on) {
    gAheadMuteFd[0] = CT_DUP(fileno(stdout)); gAheadMuteFd[1] = CT_DUP(fileno(stderr));
    CT_DUP2(fileno(gAheadNull), fileno(stdout)); CT_DUP2(fileno(gAheadNull), fileno(stderr));
  } else {
    if (gAheadMuteFd[0] >= 0) { CT_DUP2(gAheadMuteFd[0], fileno(stdout)); CT_CLOSE(gAheadMuteFd[0]); }
    if (gAheadMuteFd[1] >= 0) { CT_DUP2(gAheadMuteFd[1], fileno(stderr)); CT_CLOSE(gAheadMuteFd[1]); }
    gAheadMuteFd[0] = gAheadMuteFd[1] = -1;
  }
}
static uint8_t gAheadPred[8], gAheadPredOk;
static const uint16_t kAheadBytes[8] = { B7_FIELD_HDMA_TM, B7_FIELD_HDMA_TM + 1, B7_FIELD_HDMA_TM + 2, B7_FIELD_HDMA_TM + 3,
                                         B7_FIELD_HDMA_BGSC, B7_FIELD_HDMA_BGSC + 1, B7_FIELD_HDMA_BGSC + 2, B7_FIELD_HDMA_BGSC + 3 };
void CtSceneHdmaAheadFrame(CtScene* sc) {
  if (gAheadTr < 0) { const char* e = getenv("CT_HDMAAHEADTRACE"); gAheadTr = (e && *e && *e != '0'); }
  if (gAheadTr && gAheadPredOk && sc && sc->mem) {          // the real tick after the last look-ahead, against it
    char b[96]; int n = 0, d = 0;
    for (int k = 0; k < 8; k++) {
      uint8_t live = sc->mem->hi[B7_IMAGE(kAheadBytes[k]) - 0x10400];
      if (live != gAheadPred[k]) d = 1;
      n += snprintf(b + n, sizeof b - (size_t)n, " %02X/%02X", gAheadPred[k], live);
    }
    if (d) fprintf(stderr, "hdmaahead t%d MISS (pred/real TM TS TMW TSW SC0-3):%s\n", gAheadTrN, b);
  }
  gAheadPredOk = 0;
  gAheadOf = NULL;
  gAheadTrN++;
  if (!sc || !sc->mem || sc->rebootReq || sc->exitCommitted) return;   // no pass follows (CtSceneTick's own early outs)
  Mem* m = sc->mem;
  if (CtSceneXferFrame(sc) == CT_XF_STYLE) return;           // C0/179A's frame: C0/00DE and the NMI, no writer of them
  memcpy(&gAheadMem, m, sizeof gAheadMem);
  memcpy(&gAheadSc, sc, sizeof gAheadSc);
  gAheadSc.mem = &gAheadMem; gAheadSc.ownMem = 0;
  gAheadMem.s[MR_PAD_NEW] = 0; gAheadMem.s[MR_PAD_NEW + 1] = 0;   // C2/84EC with the held pad unchanged: no new press
  gAheadMem.s[FR_PAD_DECODED_NEW] = 0; gAheadMem.s[FR_PAD_DECODED_NEW + 1] = 0;   //   (and C2/8555's mapping of it)
  if (ctAheadStatics(NULL, 0) > sizeof gAheadKeep) return;
  ctAheadStatics(gAheadKeep, 1);
  if (!gAheadKeepMv) gAheadKeepMv = (uint8_t*)CtSpare(CtVmMoveStatics(NULL, 0), "ahead");
  if (!gAheadKeepMv) return;
  CtVmMoveStatics(gAheadKeepMv, 1);
  CtVramSinkFn vs = g_ctVramSink; g_ctVramSink = NULL;
  const int keepWm = gWm;
  // The copy shares the script heap `raw` with the live scene; the one store into it (vmTouchPush's `$7F:3781/3782`
  // mirror) is put back after the pass.
  uint8_t rawKeep[2] = { 0, 0 };
  if (sc->raw) { rawKeep[0] = sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE)]; rawKeep[1] = sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE) + 1]; }
  ctAheadMute(1);
  gWm = 0; gAheadSpec = 1; gAheadStop = 0;
  CtSceneTick(&gAheadSc);
  const int stopped = gAheadStop;
  gAheadSpec = 0; gAheadStop = 0; gWm = keepWm; g_ctVramSink = vs;
  ctAheadMute(0);
  if (sc->raw) { sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE)] = rawKeep[0]; sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE) + 1] = rawKeep[1]; }
  CtVmMoveStatics(gAheadKeepMv, 0);
  ctAheadStatics(gAheadKeep, 0);
  gAheadOf = m->s;
  if (gAheadTr) {
    char b[96]; int n = 0, d = 0;
    for (int k = 0; k < 8; k++) {
      uint8_t live = m->hi[B7_IMAGE(kAheadBytes[k]) - 0x10400], a = gAheadMem.hi[B7_IMAGE(kAheadBytes[k]) - 0x10400];
      gAheadPred[k] = a; if (a != live) d = 1;
      n += snprintf(b + n, sizeof b - (size_t)n, " %02X/%02X", live, a);
    }
    gAheadPredOk = 1;
    if (d || stopped) fprintf(stderr, "hdmaahead t%d%s (live/ahead TM TS TMW TSW SC0-3):%s\n", gAheadTrN,
                              stopped ? " STOP-SND" : "", b);
  }
}
// One shared indirect byte of bank $7F as this picture's lines read it.
int CtVmHdmaAhead(const uint8_t* w128, int off7f) {
  if (!w128) return 0;
  if (gAheadOf && w128 == gAheadOf) return ((const uint8_t*)&gAheadMem)[B7_IMAGE(off7f & 0xFFFF)];
  return w128[B7_IMAGE(off7f & 0xFFFF)];
}
// ...and the whole bank $7F so (the tables and their data, for a walk of a channel's lines).
const uint8_t* CtVmHdmaAheadBank(const uint8_t* w128) {
  if (gAheadOf && w128 == gAheadOf) return (const uint8_t*)&gAheadMem + B7_IMAGE(0);
  return w128 + B7_IMAGE(0);
}

int CtSceneActorCount(const CtScene* sc) { return sc->nobj; }
int CtSceneActorInRoom(const CtScene* sc, int obj) {
  const CtVmActor* a = &sc->actors[obj];
  if (vmPosX(sc, obj) < 0 && vmPosY(sc, obj) < 0) return 0;   // (parked: the scripts' `8B FF FF` puts an object off the map)
  return a->defined && !a->dead && a->hasPos;
}
void CtSceneActor(const CtScene* sc, int obj, int* placed, int* sprite, int* x, int* y, int* facing) {
  const CtVmActor* a = &sc->actors[obj];
  // The render predicate is $0F00, not `draw`. C0/B0FC's `JSR C0/B127 / BCC ->B11A` decides whether an object
  // is linked into the draw list, and C0/B127 wants both $1A81 shown/not removed and the camera window;
  // $0F00,X is C0/A810's latch of that pair (also used by the solid test, C0/5BC3, and CtSceneActorTouchable).
  // `draw` keeps the $1A81 sense for CtSceneActorHidden ("did a script hide it").
  *placed = a->defined && !a->dead && a->hasPos
            && ram8((Mem*)sc->mem, FV_OBJ_ACTIVE + (uint32_t)obj * 2) != 0;
  // The ROM's gate has no palette-op term: C0/A88D, C0/B127 and the OAM drain C0/CAD9 test only $1100,X bit 7,
  // $1A81,X in 1..7F and the camera window. A colour-gated swirl is hidden by the PPU window (the host's iris
  // clip, keyed on CtSceneActorColorGated).
  *sprite = a->sprite; *x = a->hasPos ? (int)vmPosX(sc, obj) : 0; *y = a->hasPos ? (int)vmPosY(sc, obj) : 0; *facing = a->facing;
  if (g_leadHeld == obj + 1) { *x = (int)g_leadHeldX; *y = (int)g_leadHeldY; }   // (where the host has him)
}
// Op 0x88 palette rotation for actor `obj`. Returns 1 and fills the rotation (start colour index, span,
// current phase) if active; a colour-gated object with no rotation of its own inherits the scene's active one.
int CtSceneActorPalRot(const CtScene* sc, int obj, int* start, int* span, int* phase) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  int e = obj;
  if (!sc->palRot[obj].active && sc->actors[obj].colorGated)
    for (int j = 0; j < sc->nobj; j++)
      if (sc->actors[j].colorGated && sc->palRot[j].active) { e = j; break; }
  if (!sc->palRot[e].active) return 0;
  *start = sc->palRot[e].start; *span = sc->palRot[e].span; *phase = sc->palRot[e].phase;
  return 1;
}
// Op 0x88 blob palette overwrite for actor `obj`. Returns the colour count (0 = none) and fills start and
// the BGR555 colours; a colour-gated object shares the emitter's blob.
int CtSceneActorPalBlob(const CtScene* sc, int obj, int* start, uint16_t* bgr) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  int e = obj;
  if (sc->palBlob[obj].n == 0 && sc->actors[obj].colorGated)
    for (int j = 0; j < sc->nobj; j++)
      if (sc->actors[j].colorGated && sc->palBlob[j].n) { e = j; break; }
  if (sc->palBlob[e].n == 0) return 0;
  *start = sc->palBlob[e].start;
  for (int i = 0; i < sc->palBlob[e].n; i++) bgr[i] = sc->palBlob[e].bgr[i];
  return sc->palBlob[e].n;
}
int CtSceneActorColorGated(const CtScene* sc, int obj) {   // 1 = an op 0x88 colour-gated sprite
  return (obj >= 0 && obj < sc->nobj) ? sc->actors[obj].colorGated : 0;
}
// Write an actor's live position. The host calls this every free-control frame for the lead so the VM
// object tracks the input-driven player and a later script that drives it starts from there.
void CtSceneSetActorPos(CtScene* sc, int obj, int x, int y) {
  if (obj < 0 || obj >= sc->nobj) return;
  vmPosSetX(sc, obj, x); vmPosSetY(sc, obj, y);
  sc->actors[obj].x = x; sc->actors[obj].y = y; sc->actors[obj].hasPos = 1;
}
// Subpixel variant (battle_ai_interp.md sec. 12): the per-frame lead sync must not floor. The ROM has one
// position storage ($1800/$1880, 1/16 px), and the player mover's fraction carries into any scripted walk
// that takes over (e.g. the D9 staging walk's step count).
void CtSceneSetActorPosF(CtScene* sc, int obj, double x, double y) {
  if (obj < 0 || obj >= sc->nobj) return;
  if (g_leadHeld == obj + 1) { g_leadHeldX = x; g_leadHeldY = y; }
  else { vmPosSetX(sc, obj, x); vmPosSetY(sc, obj, y); }
  sc->actors[obj].x = (int)x; sc->actors[obj].y = (int)y; sc->actors[obj].hasPos = 1;
}
// Right after CtSceneCreate: did the lead's own fn0 write $1800/$1880 after its arrival arm (pcLeadInitArm)?
int CtSceneLeadScriptPlaced(const CtScene* sc, int obj, double* x, double* y) {
  if (!sc || obj < 0 || obj >= sc->nobj || !sc->actors[obj].hasPos) return 0;
  if (x) *x = vmPosX(sc, obj);
  if (y) *y = vmPosY(sc, obj);
  return 1;
}

void CtSceneDebugMakeFollower(CtScene* sc, int obj, int member, int charId) {
  if (!sc || obj < 0 || obj >= sc->nobj || member < 1 || member > 2) return;
  w8(sc->mem, (int)WRAM_AT(BR_PARTY_CHAR_ID) + member, charId & 0xFF);   // register in the active party (op 0xD3 effect)
  setRam8(sc->mem, FV_OBJ_STATE + (uint32_t)obj * 2, member);   // move-mode 1/2 = follower (op 0x5C effect)
  sc->st[obj].addr = -1;                                // idle script -> CT_FOL_ROAMS true (the follow runs)
  sc->hasTask[obj] = 0; vmTicketSet(sc->mem, obj, 0); sc->vecMove[obj] = 0;   // drop any pending scripted move
  sc->actors[obj].draw = 0; sc->actors[obj].defined = 1;   // solid is kept as is, like op 0x5C: the lead's
                                                       // collision excludes followers
  int lead = sc->playerObj;                             // place it on the lead (the join start) if unplaced
  if (!sc->actors[obj].hasPos && lead >= 0 && lead < sc->nobj && sc->actors[lead].hasPos)
    CtSceneSetActorPos(sc, obj, (int)vmPosX(sc, lead), (int)vmPosY(sc, lead));
  sc->actors[obj].hasPos = 1;
}

// CT_FOL_DELAY / CT_FOL_CLAMP are unused: the follower model below is the ROM's velocity ring.
#define CT_FOL_DELAY 23
#define CT_FOL_CLAMP 15
// (the party followers' velocity ring: ct_vm_follow.c)

void CtSceneSetButtons(CtScene* sc, uint16_t heldF2) {
  if (!sc) return;
  uint8_t held = (uint8_t)(heldF2 & 0xFF);
  setRam8(sc->mem, MR_PAD_NEW, (uint8_t)(held & ~sc->btnPrev));   // NEWLY pressed
  setRam8(sc->mem, MR_PAD_HELD, held);                     // HELD
  sc->btnPrev = held;
  sc->btnHeld = heldF2;
}
// $01EB, the touch hit latch (see the struct field and op 0xB0). `obj` = the object the player's proximity
// scan overlapped this frame, or -1 for the ROM's 0x80 "nothing". Call once per frame before CtSceneTick, as
// C0/881E runs ahead of the event VM in the main loop.
void CtSceneSetTouchHit(CtScene* sc, int obj) { if (sc) sc->touchHit = obj; }
// C0/597D, the PC-object respawn of the post-menu reconcile C0/1A03: re-run one object's fn0 and reset its script
// state, so its PC loader re-reads the party. The caller owns the positions. menu2_shell_exit.md.
void CtSceneReinitObj(CtScene* sc, int obj) {
  if (!sc || obj < 0 || obj >= sc->nobj || !sc->raw) return;
  int count = sc->nobj;
  int slot0 = (sc->raw[1 + obj * 32] | (sc->raw[1 + obj * 32 + 1] << 8)) - sc->header;
  int stopAddr = -1, stopOp = -1;
  if (slot0 >= 0 && slot0 < sc->blen) {
    int br2[2] = { sc->bright, sc->brightTarget };
    runFunc(sc->body, sc->blen, sc->header, obj, count, slot0, sc->mem, sc->actors, &sc->explore, br2, &stopAddr, &stopOp, sc);
    sc->bright = br2[0]; sc->brightTarget = br2[1];
  }
  CtSS* s = &sc->st[obj];
  memset(s->ret, 0, sizeof s->ret); s->prio = 7; s->tb = 0; s->nm = 0;
  // (The visit countdown $1001,X is left as it is: C0/597D-59D8 writes $1180, $7F:0580-0900 and $1C00 and nothing
  //  else. menu2_shell_exit.md.)
  s->waitObj = -1; s->waitPrio = 0;   // (C0/597D: no $1001 write, and no $7F0A01 one)
  if (stopOp == FOP_RETURN) s->addr = stopAddr + 1;
  else if (stopOp == FOP_PC_CONTROLLER_ONCE || stopOp == FOP_PC_CONTROLLER || stopOp == FOP_YIELD ||
      stopOp == FOP_HALT) s->addr = stopAddr;
  else s->addr = -1;
  // C0/59A5-59AB `INX / TXA / LDX $6D / STA $1180,X`: the walk's end is the object's script pointer in WRAM at once --
  // a respawned object the runner then skips (dead, `$1100` bit 7: C0/58F6) keeps it. MEASURED, the ending's leg e16
  // (1D3, the exchange's C0/1A03): Marle's object 1 reads 04F9 on the cartridge from f403; the port's kept the 0500 of
  // its last visit before the menu.
  if (s->addr >= 0) {
    uint32_t ipw = (uint32_t)(s->addr + CTW_IPOFF(sc));
    setRam8(sc->mem, FV_OBJ_IP + (uint32_t)obj * 2, ipw & 0xFF);
    setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)obj * 2, (ipw >> 8) & 0xFF);
  }
  sc->hasTask[obj] = 0;                        // (the ticket $1A01 and the latch $7F0B00 stand: C0/597D stores neither)
  sc->folRoamPrev[obj] = 1;
  // The lead is the slot-0 object (C0/426A's `$0197`, the rule CtSceneCreate and the seed apply): an exchange
  // that puts another character first hands the controls to its object. MEASURED, the ending's leg e16 (1D3, `C8 00`:
  // Marle, Crono, Ayla -> Robo, Frog, Ayla): the cartridge's Robo (object 4) walks up at f917; the port kept steering
  // Marle's object 1, dead since the exchange, and nobody moved.
  if (vmMode(sc, obj) == 0) { sc->playerObj = obj; sc->playerLoaded = 1; }
}

// C0/1A03's party reconcile: when $7E:2980-82 differ from the shadow $0194-0196, it respawns (C0/597D) every
// character's object from the table $018D..$0193, in the order 0,1,2,4,3,5,6. Returns the number respawned.
// menu2_shell_exit.md.
int CtSceneReconcileParty(CtScene* sc) {
  if (!sc) return 0;
  static const int kOrder[7] = { 0, 1, 2, 4, 3, 5, 6 };   // C0/1A03's own character order
  int n = 0;
  for (int i = 0; i < 7; i++) {
    uint8_t x = ram8(sc->mem, FV_PC_OBJECT + (uint32_t)kOrder[i]);   // 1A1E LDA $8D,char / 1A20 BMI -> skip
    if (x & 0x80) continue;
    int o = x / 2;
    if (o >= sc->nobj) continue;
    CtSceneReinitObj(sc, o);                                 // 1A22 STA $6D / 1A24 JSR C0/597D
    n++;
  }
  return n;
}

// The battle epilogue's dead mark (battle_forest_return.md AD.3c): `$1A81` = 0 and the `$1000` bit 7 pause; draw = 2
// tags it removed. Not the port's `dead` (`$1100` bit 7, op 0x0A): a script can undo this mark (op 0x0C C0/6282, op
// 0x90 C0/4CD5) and the cartridge then draws it.
void CtSceneBattleRemoveObj(CtScene* sc, int obj) {
  if (!sc || obj < 0 || obj >= sc->nobj) return;
  sc->actors[obj].draw = 2;   // (THE BATTLE'S MARK IS TWO BYTES)
  sc->actors[obj].cadPause = 1;                     // = the $1000 bit 7 stored below: C0/59EC and C0/5AD1 read it
  // ...and the ROM's own dead mark, C0/07ED-080C: `$1000,Y |= 80` and `$1A81,Y = 00` (not 0x80: the next battle's
  // eligibility scan C0/0623-0635 takes `BMI`). battle_forest_return.md.
  setRam8(sc->mem, FV_OBJ_VISIBLE + (uint32_t)obj * 2, 0x00);            // C0/0809
  setRam8(sc->mem, FV_OBJ_SCHED_PERIOD + (uint32_t)obj * 2,
     (uint8_t)(ram8(sc->mem, FV_OBJ_SCHED_PERIOD + (uint32_t)obj * 2) | 0x80));   // C0/07F6
  // ...and nothing else: the mover's pair $1A80,X (the task) / $1A01,X (the ticket) and its velocity $1900/$1980,X are
  // the page C0/0905 restored, and C0/734C (the `$1A81` bit-7 arm) only relinks the draw list ($0B00/$0B01). So a step in
  // flight when the fight began is taken after it: the integrator C0/AA07 runs for every ticket whatever $1000 bit 7
  // pauses (playthrough leg 93, 1BE: obj 19 restored with $1A27 = 01 took its step at f87861, C0:AA98, on the cartridge).
}

// ---- C0/595C: obj0's slot 1, run to its terminator (disasm/notes/obj0_slot1_runner.md) ----
// Callers: C0/56C8 (the load), C0/0206 (the menu exit), C0/0330 (the battle return). obj0's own script state is
// untouched (the saved CtSS restores it). Returns the frames its sound posts cost; its CPU time is priced op by op
// (field_cost.c vm595C, ct_vm_op_cycles): -1 when no ROM image is attached, *why names a path the pricing misses.
static long gSlot1Cyc = -1; static const char* gSlot1Why = NULL;
long CtSceneSlot1Cycles(const char** why) { if (why) *why = gSlot1Why; return gSlot1Cyc; }
int CtSceneRunObj0Slot1(CtScene* sc, const char* site) {
  gSlot1Cyc = -1; gSlot1Why = NULL;
  if (!sc || sc->nobj <= 0) return 0;
  int fn1 = fpPtr(sc, 0, 1);
  if (fn1 < 0 || fn1 >= sc->blen) return 0;
  long s1cyc = 116; const char* s1why = NULL;           // 595C-5966: REP / STZ $6D / LDA $7F2003 / TAX / SEP
  const int freeze0 = sc->sndFreezeFrames;
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_SLOT1TRACE"); tr = (e && *e) ? 1 : 0; }
  char line[512]; int ln = 0;
  if (tr) ln = snprintf(line, sizeof line, "slot1: %s ops", site ? site : "?");
  CtSS saved = sc->st[0];
  // (the wait counter $7F0A01 is obj0's own and C0/595C does not touch it: fn1's waits count on from what it holds)
  sc->st[0].addr = fn1; sc->st[0].prio = 0; sc->st[0].waitObj = -1; sc->st[0].nm = 0;
  // C0/595C writes no $1001,X (the queue build's countdown, which step() does not read): an op 0x87 inside fn1 re-arms
  // it (C0/488B `STA $1001,X`) and that count stays -- obj0's first visit after a load waits for it (loc 16B's fn1
  // `87 01`: obj0 runs a frame after the wing's turrets, out of phase with them).
  const char* why = "guard";
  for (int guard = 0; guard < 600; guard++) {
    int at = sc->st[0].addr;
    if (at < 0 || at >= sc->blen) { why = "off"; break; }
    if (sc->body[at] == FOP_RETURN) { why = "end"; break; }  // 5967 LDA / BEQ ->597C
    if (tr && ln < (int)sizeof line - 16) ln += snprintf(line + ln, sizeof line - ln, " %02X@%04X", sc->body[at], at);
    vmOpCost(sc->mem, sc->body, sc->blen, at, 0);       // a load's op, priced as C0/5977 dispatches it
    if (gRomImg)                                        // 5967 LDA / BEQ (32), 596D-5977 dispatch (154), 597A BRA (18)
      s1cyc += 32 + 154 + ct_vm_op_cycles(gRomImg, gRomImgLen, sc->mem->s, sc->body, sc->blen, at, 0, &s1why) + 18;
    int op = sc->body[at];
    step(sc, 0);                                        // 5977 JSR ($5D6E,X): its carry is ignored
    // 597A BRA ->5967 whatever the handler returned: a wait op (C0/2F96, C0/2FC6-2FF9) is dispatched again at once and
    // counts out here, so a wait inside fn1 costs no frame. obj0_slot1_runner.md.
    if (sc->st[0].addr == at && (op == FOP_WAIT || op == FOP_WAIT_4 || op == FOP_WAIT_8 || op == FOP_WAIT_16 ||
        op == FOP_WAIT_32)) continue;
    if (sc->st[0].addr == at) { why = "parked"; break; } // the ROM would never leave C0/595C
  }
  int endAt = sc->st[0].addr;
  if (gRomImg) {                                        // the terminator: 5967 LDA / BEQ, 597C RTS
    gSlot1Cyc = s1cyc + 32 + 58;
    gSlot1Why = strcmp(why, "end") ? "slot-1 run did not reach its terminator" : s1why;
  }
  int dc = ram8(sc->mem, FV_OBJ_SCHED_COUNTDOWN);       // what fn1's ops left in $1001 (op 0x87), else the saved count
  sc->st[0] = saved; sc->st[0].dc = dc;   // (the wait counter is $7F0A01 itself: fn1's waits leave it there)
  // obj0 before -> after: the ROM's runner leaves $1180/$1C00 alone, so the two must agree
  if (tr) fprintf(stderr, "%s %s@%04X obj0 @%04X p%d -> @%04X p%d\n", line, why, endAt & 0xFFFF,
                  saved.addr & 0xFFFF, saved.prio, sc->st[0].addr & 0xFFFF, sc->st[0].prio);
  if (tr && sc->sndFreezeFrames != freeze0)              // (its own line: tools match the line above to its end)
    fprintf(stderr, "slot1: %s sound posts %d frame(s)\n", site ? site : "?", sc->sndFreezeFrames - freeze0);
  return sc->sndFreezeFrames - freeze0;
}

// The post-victory field resume, C0/0330 -> C0/5B1F (battle_forest_return.md AD.3b/AD.5 step 3): seeds the arrival
// barrier $7F03FE to 3 - nFollowers and calls the regroup block (sc->rgBase) on each follower PC at priority 0. No
// followers: control directly (C0/0359). No-op without rgBase.
void CtSceneBattleReturn(CtScene* sc) {
  if (!sc || sc->rgBase < 0) return;
  int fol[2] = { -1, -1 };
  int nf = ctPartyFollowers(sc, fol);                  // 0355 `LDA $99 / BPL`, 036D `LDA $9B / BPL`
  w8(sc->mem, LOC + 0xFF * 2, (3 - nf) & 0xFF);      // loc[0xFF] seed = 3 - nFollowers (the barrier target 3)
  if (nf == 0) {                                       // C0/0359: no followers -> restore control directly
    sc->explore = 1; setRam8(sc->mem, FR_PLAYER_CONTROL, 1); setRam8(sc->mem, FV_LOCAL_VARS + 0xFF * 2, 3);   // 0359 LDA #01 / STA $1F / LDA #03 / STA $7F03FE
    return;
  }
  for (int i = 0; i < nf; i++) {                       // C0/5B1F: prioritized VM CALL of the RETURN block
    int o = fol[i]; CtSS* s = &sc->st[o];
    if (s->prio < 1) continue;                         // 5B26: only CALL if current prio >= 1 (idle=7 passes)
    if (s->addr >= 0) s->ret[s->prio] = ssPushAddr(s); // 5B41: push the current IP ($1180) under the current priority
    s->addr = sc->rgBase;                              // 5B4C: IP := the regroup block (our addr = op position)
    s->prio = 0;                                       // 5B54: priority := 0
    ctSetDc(sc, o, 0);                                 // 5B5F STZ $1001,X: eligible on the next build
    s->nm = 0;                            // (the call latch $7F0980 is not 5B1F's: it survives, as a pre-empt's)
    vmTicketStop(sc, o);                               // 5B59/5B5C: STZ $1A80 (velocity) / $1A01 (ticket)
    sc->vecMove[o] = 0;
  }
  // 0384-0388 `LDA $AB / STA $AC / STA $AD`: both followers' read cursors back on the ring's head, so after the
  // regroup each follows the lead only once the head has run its gap again.
  { uint8_t h = (uint8_t)ram8(sc->mem, FV_RING_HEAD); setRam8(sc->mem, MR_FIELD_FOLLOW_RING_CURSOR, h); setRam8(sc->mem, MR_FIELD_FOLLOW_RING_CURSOR + 1, h); }
}
// ---- C0/1CFC: the action-button probe (disasm/notes/field_action_probe.md sec. 2-3) ----
// The scan walks down from the object count and the first object the per-facing range test (1D3A `JSR ($1D56,X)`)
// accepts wins: `CMP #01C0` along the faced axis, `CMP #00C0` across. The first SBC has no SEC: it inherits 1D36
// `CPX $97`'s carry (1D48's `CMP #07` on the mode-7 arm), so a lower-index object measures one subpixel further.
int CtVmActBoxAt(int mx, int my, int cx, int cy, int carry0, int facing) {
  int primaryY = (facing <= 1);                                     // 0 up / 1 down are the Y arms
  int wantPos  = (facing == 1 || facing == 3);                      // down / right require d >= 0
  int p = primaryY ? cy : cx, pm = primaryY ? my : mx;
  int q = primaryY ? cx : cy, qm = primaryY ? mx : my;
  uint16_t a = (uint16_t)(p - pm - (1 - carry0));                   // the first SBC, carry per above
  if (wantPos) { if (a & 0x8000) return 0; }                        // BMI -> 1DA7
  else         { if (!(a & 0x8000)) return 0;                       // BPL -> 1DA7
                 a = (uint16_t)~a; }                                // EOR #FFFF
  if (a >= 0x01C0) return 0;                                        // CMP #01C0 / BCS -> 1DA7
  uint16_t b = (uint16_t)(q - qm - 1);                              // the second SBC, carry 0
  if (b & 0x8000) b = (uint16_t)~b;                                 // BPL +3 skips the EOR
  return b < 0x00C0;                                                // CMP #00C0 / BCS -> 1DA7
}
// The scan itself. Returns the target object index, or -1 for "no target" ($EB = $80, carry clear).
// `facing` is the player's $1600 byte (0 up / 1 down / 2 left / 3 right), which `AND #0006` turns into the
// handler index.
int CtSceneActionProbe(const CtScene* sc, int playerObj, int facing) {
  if (!sc || playerObj < 0 || playerObj >= sc->nobj) return -1;
  Mem* m = (Mem*)sc->mem;
  uint32_t pX2 = (uint32_t)playerObj * 2;
  int px = ram8(m, MR_FIELD_OBJ_X + pX2) | (ram8(m, MR_FIELD_OBJ_X + 1 + pX2) << 8);   // 1D08: $C3
  int py = ram8(m, MR_FIELD_OBJ_Y + pX2) | (ram8(m, MR_FIELD_OBJ_Y + 1 + pX2) << 8);   // 1D0F: $C5
  // 1D16 starts at the object count and walks down. Whether $7F2000 holds nobj or nobj-1 does not matter:
  // a one-past object has no $0F00 and 1D1C skips it.
  for (int obj = sc->nobj - 1; obj >= 1; obj--) {                   // 1D21's `BNE` never probes obj0
    if (!sc->actors[obj].hasPos) continue;                          // no position -> no $1800 to read
    uint32_t X2 = (uint32_t)obj * 2;
    if (ram8(m, FV_OBJ_ACTIVE + X2) == 0) continue;                 // 1D1C: LDA $0F00,X / BNE
    int cls = ram8(m, FV_OBJ_STATE + X2);
    if (cls & 0x80) continue;                                       // 1D2D: BMI
    int carry0;
    if (cls == 0x07) carry0 = 1;                                    // 1D32/1D48: the arm that does not
    else {                                                          //   skip the player; C = 1 (CMP #07)
      if (obj == playerObj) continue;                               // 1D36: CPX $97 / BEQ
      carry0 = (obj > playerObj);                                   // 1D36's CPX, equality already gone
    }
    int cx = ram8(m, MR_FIELD_OBJ_X + X2) | (ram8(m, MR_FIELD_OBJ_X + 1 + X2) << 8);
    int cy = ram8(m, MR_FIELD_OBJ_Y + X2) | (ram8(m, MR_FIELD_OBJ_Y + 1 + X2) << 8);
    if (CtVmActBoxAt(px, py, cx, cy, carry0, facing & 3)) return obj;   // 1D45: the first hit wins
  }
  return -1;                                                        // 1D25: $EB = $80, CLC
}
// Can the player activate (action button) this object? It needs a position and a non-empty function 1, but
// not necessarily a sprite (a sprite-less coordinate object can have one). The activate scan C0/1CFC skips an
// object whose $0F00,X is 0: the C0/A810 activation latch, not the script's own visibility flag $1A81.
int CtSceneActorActivatable(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  const CtVmActor* a = &sc->actors[obj];
  if (a->dead || !a->hasPos) return 0;
  if (ram8((Mem*)sc->mem, FV_OBJ_ACTIVE + (uint32_t)obj * 2) == 0) return 0;
  int fn = fpPtr((CtScene*)sc, obj, 1);
  return fn >= 0 && fn < sc->blen && sc->body[fn] != FOP_RETURN;  // fn1 exists and is not an empty Return
}
// Can the player touch-trigger this object (walk onto it)? Like Activatable but for function 2 (the touch
// slot). The proximity scan C0/9923 gates on the activation latch, not on a sprite: C0/9933 `LDA $0F00,X /
// BNE ->9945` (zero means skip), so an off-camera object is untouchable whatever its $1A81 says.
int CtSceneActorTouchable(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  const CtVmActor* a = &sc->actors[obj];
  if (a->dead || !a->hasPos) return 0;
  if (ram8((Mem*)sc->mem, FV_OBJ_ACTIVE + (uint32_t)obj * 2) == 0) return 0;
  int fn = fpPtr((CtScene*)sc, obj, 2);
  return fn >= 0 && fn < sc->blen && sc->body[fn] != FOP_RETURN;  // fn2 exists and is not an empty Return
}
// Has the VM explicitly hidden this object (op 0x91 draw = 1 / op 0x7E draw = 2)? Distinct from "not placed":
// it needs a positioned sprite that was hidden, so the field renderer can drop the lead PC during a script hide
// without hiding a lead PC that simply has no VM position.
int CtSceneActorHidden(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  const CtVmActor* a = &sc->actors[obj];
  return a->defined && a->hasPos && !a->dead && a->draw != 0;
}
// The player-controlled object: the lead PC ($0197, see CtSceneCreateIn). Its index varies per scene. The
// field engine renders this object as the player and skips it in the actor loop.
int CtScenePlayerObj(const CtScene* sc) { return sc->playerObj; }   // cached in CtSceneCreate
int CtScenePlayerLoaded(const CtScene* sc) { return sc ? sc->playerLoaded : 0; }
int CtSceneActorMoving(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 0;
  // hasTask alone, not the ticket $1A01,X too: the ticket reaches 0 at the end of each segment before step() issues the
  // next, so the walk anim would blink to idle for a frame. hasTask stays 1 until arrival.
  return sc->hasTask[obj];
}
int CtSceneActorVecMove(const CtScene* sc, int obj) {   // 1 = active move is a vector slide (op 0x9C/0x9D):
  if (obj < 0 || obj >= sc->nobj) return 0;             // the actor keeps its idle pose, no walk cycle
  return sc->vecMove[obj];
}

int CtSceneActorSolid(const CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return 1;
  return sc->actors[obj].solid;                     // $1B01,X bit 0; load-sprite sets 1, op 0x84 overrides
}

// ---- Invoke prologue (C0/5AC5 activate, C0/3154 touch) ----
// Four bails: $1C01,X != 0 (a pending cross-object wait), $1100,X bit 7, $1000,X bit 7 (paused: only this prologue
// refuses it) and $1C00,X < #02 (activate) / #03 (touch). `prio` stands in for $1C00,X. Checked by `ct.exe
// --sweepact`. field_action_probe.md.
int CtVmInvokeGate(const uint8_t* w, int obj, int prio, int minPrio) {
  if (obj < 0) return 0;
  if (w) {
    uint32_t X = (uint32_t)obj * 2;                    // per-object tables are obj*2 strided
    if (w[FV_OBJ_CALL_BUSY + X] != 0) return 0;                  // 5AC7
    if (w[FV_OBJ_STATE + X] & 0x80) return 0;                // 5ACC
    if (w[FV_OBJ_SCHED_PERIOD + X] & 0x80) return 0;                // 5AD1
  }
  return (prio & 0xFF) >= minPrio;                    // 5AD6 CMP #02 (activate) / 3168 CMP #03 (touch)
}

// Run object `obj`'s activate (slot 1) at priority 1 (ports engine.activate -> _call(obj,1,1)).
void CtSceneActivate(CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return;
  CtSS* st = &sc->st[obj];
  if (!CtVmInvokeGate(CtSceneMem7E(sc), obj, st->prio, 2)) return;   // C0/5AC5, CMP #02
  if (st->addr >= 0) st->ret[st->prio] = ssPushAddr(st);   // save current ($1180) to resume after
  int fn = fpPtr(sc, obj, 1);
  if (fn < 0 || fn >= sc->blen) return;
  st->addr = fn; st->prio = 1; st->tb = 0;
  ctSetDc(sc, obj, 0);                                 // the activate path's STZ $1001,X (C0/3264ff family)
  vmTicketStop(sc, obj);                               // talking stops the NPC's in-flight move, so no walk
                                                       // anim lingers through the dialogue; it re-issues on return
}

// Test surface (CT_CALLFN): issue the request ops 0x02..0x07 issue, and nothing more, so functions in slots
// 3..15 (reached otherwise only by another object's call op) can be driven headless. It hands reqOp the same
// (target, function, priority) triple step()'s 0x02-0x07 arm does.
void CtSceneRequestFn(CtScene* sc, int obj, int slot, int prio) {
  if (!sc || obj < 0 || obj >= sc->nobj) return;
  reqOp(sc, obj, slot & 0x0F, prio & 0x0F);
}

// C0/31B1, the push (C0/3154's tail): a touched object whose $1B01,X has bit 1 is shoved one tile the way the lead
// faces by the engine's program at $7F3780 (C0/5D68: `96 tx ty / FF 9D / 00`), one at a time ($54 bit 1), unless
// the tile there is mover-solid ($7E7040,X). field_touch_preempt.md.
static void vmTouchPush(CtScene* sc, int obj) {
  Mem* m = sc->mem; CtSS* st = &sc->st[obj];
  uint32_t X = (uint32_t)obj * 2;
  if (ram8(m, FR_SCRIPT_REQUEST_FLAGS) & 0x02) return;                      // 31B1-31B5
  if ((st->prio & 0xFF) == 0) return;                                       // 31BC-31BF
  if (!(ram8(m, FV_OBJ_SOLID + X) & 0x02)) return;                          // 31C4-31CB
  int f = ram8(m, FV_OBJ_FACING + (uint32_t)ram8(m, FV_PARTY_LEAD));        // 31CD-31CF
  int tx = ram8(m, MR_FIELD_OBJ_X + 1 + X), ty = ram8(m, MR_FIELD_OBJ_Y + 1 + X);
  if (f == 0) { if (ty == 0) return; ty--; }                                // 3202-3209
  else if (f == 1) ty = (ty + 1) & 0xFF;                                    // 3217-321C
  else if (f == 2) { if (tx == 0) return; tx--; }                           // 31ED-31F6
  else tx = (tx + 1) & 0xFF;                                                // 31DA-31E1
  uint32_t word = (uint32_t)(ty << 8 | tx);
  if (ram8(m, FR_TILE_PROP2 + word) & 0x80) return;                         // LDA $7E7040,X / BMI -> 31B9
  setRam8(m, FV_SHOVE_PROGRAM_TILE, (uint8_t)tx); setRam8(m, FV_SHOVE_PROGRAM_TILE + 1, (uint8_t)ty);   // 322B STA $7F2001,X (X = 1780)
  sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE)] = (uint8_t)tx; sc->raw[SCRIPT_AT(FV_SHOVE_PROGRAM_TILE) + 1] = (uint8_t)ty;   //   the runner reads its own copy
  if (st->addr >= 0) st->ret[st->prio] = ssPushAddr(st);                    // 3232-324B
  st->addr = SCRIPT_IP(FV_SHOVE_PROGRAM) - sc->header; st->prio = 0; st->tb = 0;   // 324F-325B
  ctSetDc(sc, obj, 0);                                                      // 3264 STZ $1001,X
  vmTicketStop(sc, obj);                                                    // 325E / 3261 STZ $1A80,X / $1A01,X
  setRam8(m, FR_SCRIPT_REQUEST_FLAGS, (uint8_t)(ram8(m, FR_SCRIPT_REQUEST_FLAGS) | 0x02));   // 3267 LDA #02 / TSB $54
}
void CtSceneTouch(CtScene* sc, int obj) {
  if (obj < 0 || obj >= sc->nobj) return;
  CtSS* st = &sc->st[obj];
  // The same prologue as the activate (CtVmInvokeGate), with `CMP #03`. The two bails differ: the refusals go to
  // 31B0 `RTS`, the priority test to 31AD `JSR C0/31B1`, so the push runs whether or not fn2 was installed.
  // The touch-start runs fn2 at priority 2 (C0/319F `LDA #02 / STA $1C00,X`), not 1, leaving priority 1 open for
  // the helper functions a touch cutscene calls; it skips only if already busy at prio < 3 (C0/3165).
  if (!CtVmInvokeGate(CtSceneMem7E(sc), obj, 0xFF, 0)) return;            // 3156-3163 -> 31B0
  if (CtVmInvokeGate(NULL, obj, st->prio, 3)) {                             // 3165-316A CMP #03 / BCC ->31AD
    int fn = fpPtr(sc, obj, 2);
    if (fn >= 0 && fn < sc->blen) {
      if (st->addr >= 0) st->ret[st->prio] = ssPushAddr(st);   // push the running fn ($1180) to its return slot
      st->addr = fn; st->prio = 2; st->tb = 0;              // C0/319F: fn2 at priority 2
      { uint32_t ipw = (uint32_t)(fn + sc->header);         // C0/319A STA $1180,X, in WRAM now (as a CALL's, above)
        setRam8(sc->mem, FV_OBJ_IP + (uint32_t)obj * 2, ipw & 0xFF); setRam8(sc->mem, FV_OBJ_IP + 1 + (uint32_t)obj * 2, (ipw >> 8) & 0xFF); }
      ctSetDc(sc, obj, 0);                                  // 31AA STZ $1001,X (beside the 1A80/1A01 zeroes below)
      vmTicketStop(sc, obj);                               // the touch stops the actor's in-flight move
    }
  }
  vmTouchPush(sc, obj);                                    // 31AD JSR C0/31B1
}

int CtSceneTextbox(const CtScene* sc, int* tableAddr, int* strIndex) {
  if (tableAddr) *tableAddr = sc->tbTableAtShow;     // the table as of when the box opened
  if (strIndex) *strIndex = sc->tbIndex;
  return sc->textbox;
}

// (the textbox unpark (the box machine's own $0129): ct_vm_textbox.c)

// ---- Debug save/load of the full live scene state (Belthasar F5/F9) ----
// A whole-struct snapshot of the VM plus the WRAM image. The pointers in CtScene (raw/body, mem)
// are scrubbed on save and preserved on load, so only the dynamic state is restored. Same scene
// only (nobj must match). Debug only.
#define CT_STATE_MAGIC 0x53465443u   /* 'CTFS' LE */
#define CT_STATE_VERSION 6u          /* v2: version field, scrubbed pointers. v3: the WRAM image follows the
                                        struct. v4: the $0F80 row (op 0x8E's sprite-priority byte) is RAM the
                                        renderer reads; a v3 state still loads, its row rebuilt from the old
                                        `sprPrio` mirror (0 = auto, 0x80). v5: a waiting op 04/07 is the ROM's
                                        -- the IP on the op, the latch $7F0980,X set (vmSchedOp); a v3/v4 state's
                                        waiter (waitObj / callAddr, the IP past the op) is translated on load.
                                        v6: a step's latch $7F0B00,X is RAM; an older state's is taken from its
                                        `b00` member. */
static int stateVersionLoads(uint32_t ver) { return ver >= 3u && ver <= CT_STATE_VERSION; }
// The size a CTFS file's header must name to load in this build (Belthasar --statesize; tools/fixtures.py reads it to
// tell a stale fixture from a current one).
unsigned CtSceneStateSize(void) { return (unsigned)sizeof(CtScene); }
unsigned CtSceneStateVersion(void) { return CT_STATE_VERSION; }
int CtSceneSaveState(const CtScene* sc, const char* path, const double player[4]) {
  FILE* f = fopen(path, "wb");
  if (!f) return 0;
  uint32_t magic = CT_STATE_MAGIC, ver = CT_STATE_VERSION, sz = (uint32_t)sizeof(CtScene);
  CtScene* cp = (CtScene*)malloc(sizeof(CtScene));   // serialize a copy with the live heap pointers
  if (!cp) { fclose(f); return 0; }                  // scrubbed (load overwrites them anyway), so no
  memcpy(cp, sc, sizeof(CtScene));                   // heap addresses reach the disk
  cp->raw = NULL; cp->body = NULL; cp->mem = NULL;
  int ok = fwrite(&magic, 4, 1, f) == 1 && fwrite(&ver, 4, 1, f) == 1 && fwrite(&sz, 4, 1, f) == 1
        && fwrite(cp, sizeof(CtScene), 1, f) == 1
        && fwrite(player, sizeof(double), 4, f) == 4    // the field player state {px,py,pz,pfac}
        && sc->mem && fwrite(sc->mem, sizeof *sc->mem, 1, f) == 1;   // ...and the WRAM image (v3)
  free(cp);
  fclose(f);
  return ok;
}
int CtSceneLoadState(CtScene* sc, const char* path, double player[4]) {
  FILE* f = fopen(path, "rb");
  if (!f) return 0;
  uint32_t magic = 0, ver = 0, sz = 0;
  if (fread(&magic, 4, 1, f) != 1 || fread(&ver, 4, 1, f) != 1 || fread(&sz, 4, 1, f) != 1
      || magic != CT_STATE_MAGIC) { fclose(f); return 0; }
  if (!stateVersionLoads(ver)) {                    // a pre-versioning (v1) state reads its sz field here
    fprintf(stderr, "[state] version mismatch: state v%u, engine v%u\n", ver, CT_STATE_VERSION);
    fclose(f); return 0;
  }
  if (sz != (uint32_t)sizeof(CtScene)) {            // the file is a raw CtScene: any change to the struct makes it stale
    fprintf(stderr, "[state] layout mismatch: the state's CtScene is %u bytes, this build's %u -- the snapshot is from "
                    "another build (a fixture: tools/fixtures.py remakes it)\n", sz, (unsigned)sizeof(CtScene));
    fclose(f); return 0;
  }
  CtScene* tmp = (CtScene*)malloc(sizeof(CtScene));
  if (!tmp) { fclose(f); return 0; }
  int got = fread(tmp, sizeof(CtScene), 1, f) == 1;
  int havePlayer = got && fread(player, sizeof(double), 4, f) == 4;  // {px,py,pz,pfac}
  // The image is read into a temp first: a short or corrupt tail must not leave the live WRAM half-written.
  Mem* img = (got && havePlayer) ? (Mem*)malloc(sizeof(Mem)) : NULL;
  int haveImg = img && fread(img, sizeof(Mem), 1, f) == 1;
  fclose(f);
  if (!got || tmp->nobj != sc->nobj || !haveImg) { free(tmp); free(img); return 0; }
  uint8_t* raw = sc->raw; const uint8_t* body = sc->body;           // preserve the live pointers (static scene data)
  Mem* mem = sc->mem; int own = sc->ownMem;                        // ...and the WRAM the host owns
  memcpy(sc, tmp, sizeof(CtScene));
  sc->raw = raw; sc->body = body;
  sc->mem = mem; sc->ownMem = own;
  // The image is copied into the live buffer rather than repointing at the temp: the overworld's `w->wram`
  // and the audio service hold that pointer.
  if (sc->mem) memcpy(sc->mem, img, sizeof(Mem));
  if (sc->mem) CtObjRecordsFromImage(sc->mem->s);     // (the image's records are another moment's)
  if (sc->mem && ver == 3u) {                        // legacy v3: rebuild the $0F80 row from the old mirror
    for (int i = 0; i < sc->nobj && i < 64; i++) {
      int v = sc->actors[i].sprPrio;
      setRam8(sc->mem, FV_OBJ_PRIO_MODE + (uint32_t)i * 2, v ? (v & 0xFF) : 0x80);
    }
    fprintf(stderr, "[state] v3 state: $0F80 sprite-priority row rebuilt from the engine mirror (%d objects)\n", sc->nobj);
  }
  if (sc->mem && ver < 5u) {                         // v3/v4: the old waiter -> the ROM's (C0/6109-61E8)
    // The old runner held a 04/07's wait in waitObj (>= 0 exactly while the ROM's latch $7F0980,X is set: a pre-empted
    // waiter kept it through the RETURN that brings it back to the op) and parked the IP just past the op, with the op
    // in callAddr. vmSchedOp keeps the IP on the op and polls through the latch, which the old runner never wrote.
    int n = 0;
    for (int i = 0; i < sc->nobj && i < 64; i++) {
      CtSS* s = &sc->st[i];
      int waiting = s->waitObj >= 0;
      if (waiting && s->callAddr >= 0 && s->addr == s->callAddr + 3) s->addr = s->callAddr;
      sc->mem->s[FV_CALL_LATCH + (uint32_t)i * 2] = (uint8_t)(waiting ? 1 : 0);
      if (waiting) n++;
      s->waitObj = -1; s->waitPrio = 0; s->callAddr = -1;
    }
    fprintf(stderr, "[state] v%u state: %d waiting call(s) moved onto their op, the $7F0980 latch set\n", ver, n);
  }
  if (sc->mem && ver < 6u)                           // v3-v5: the latches the mover kept in C -> $7F0B00,X and $1A80,X, which
    for (int i = 0; i < sc->nobj && i < 64; i++) {   //   is set only while the object is parked on a leg-counted op
      int at = sc->st[i].addr, op = at >= 0 && at < sc->blen ? sc->body[at] : 0;
      int leg = op == FOP_LEAP_TO_TILE || op == FOP_WALK_HEADING || (op >= FOP_WALK_TO_OBJ_TIMED && op <= FOP_WALK_TO_TILE_TIMED) ||
          op == FOP_MOVE_HEADING || op == FOP_MOVE_HEADING_LOCAL;
      sc->mem->s[FV_OBJ_STEP_FREE + i * 2] = (uint8_t)sc->b00[i];
      sc->mem->s[FV_OBJ_LEG_ARMED + i * 2] = (uint8_t)(leg && sc->hasTask[i] != 0);
    }
  free(tmp); free(img);
  return 2;
}
// The location a snapshot was taken in: $0100 of the WRAM image that closes it (v3/v4), so the host can load that
// scene before CtSceneLoadState, which is same-scene only. `flags` (0x200 bytes, may be NULL) takes the image's
// $7F:0000 story page, for the scene's create-time fn0 pass. -1 if the file is not a loadable snapshot.
int CtSceneStateLoc(const char* path, uint8_t* flags) {
  FILE* f = fopen(path, "rb");
  if (!f) return -1;
  uint32_t magic = 0, ver = 0, sz = 0; uint8_t loc[2];
  long img = 0;
  int ok = fread(&magic, 4, 1, f) == 1 && fread(&ver, 4, 1, f) == 1 && fread(&sz, 4, 1, f) == 1
        && magic == CT_STATE_MAGIC && stateVersionLoads(ver) && sz == (uint32_t)sizeof(CtScene);
  if (ok) img = (long)(12 + sz + 4 * sizeof(double));                    // header, CtScene, player[4] -> the image
  ok = ok && fseek(f, img + 0x0100, SEEK_SET) == 0 && fread(loc, 1, 2, f) == 2;
  if (ok && flags) ok = fseek(f, img + (long)offsetof(Mem, g), SEEK_SET) == 0 && fread(flags, 1, 0x200, f) == 0x200;
  fclose(f);
  return ok ? ((loc[0] | (loc[1] << 8)) & 0x1FF) : -1;
}
void CtSceneActorSetFacing(CtScene* sc, int i, int facing) {
  if (i >= 0 && i < sc->nobj) vmSetFacing(sc->mem, &sc->actors[i], i, facing);
}
void CtSceneAnimFinished(CtScene* sc, int i) {
  if (i < 0 || i >= sc->nobj) return;
  // The ROM's completion condition is $7F0B01,X == 1 (C0/2EA2), driven 2 -> 1 by the frame legs CtSceneTick
  // runs (CtAnimTimerTick's CA4F arm, CtFieldFrameLookup's CBA4 arm) when the legs are on and a ROM image is
  // there. Then this renderer signal decides nothing; writing the byte here would replace the ROM's clock.
  if (legsOn() && gRomImg) return;
  // Stand-in for a host with no drain (CT_FRAMELEGS=0, or no ROM): the renderer's end of playback replaces
  // the ticker's 2 -> 1.
  uint8_t* w = (uint8_t*)sc->mem; int x = i * 2;
  if (w[FV_OBJ_ANIM_PLAY + x] == 2 && w[FV_OBJ_ANIM_OP_STATE + x] >= 2) w[FV_OBJ_ANIM_OP_STATE + x] = 1;
  sc->actors[i].animBusy = 0;
  sc->actors[i].animSeedFrame = -1;
}
int CtSceneActorAnim(const CtScene* sc, int i, int* mode, int* index, int* il, int* loops, int* staticFrame) {
  if (i < 0 || i >= sc->nobj) { *mode = 0; *index = 0; *il = 0; *loops = 0; *staticFrame = 0; return 0; }
  const CtVmActor* a = &sc->actors[i];
  *mode = a->animMode; *index = a->animIndex; *il = a->animIl; *loops = a->animLoops;
  // Mode 2 surfaces the $1681,X resume step through this out-param; mode 3 surfaces the $1301,X held frame.
  // They are different bytes and the mode-2 arm never reads $1301 (C0/2EE0-2EE3 stores the anim id then
  // `STZ $1681,X`), so mode 2 falls back to 0, the cursor the arm writes, not to animStatic (an `AC n`
  // before an `AB m` must not start the anim at step n).
  *staticFrame = (a->animMode == 2) ? (a->animSeedFrame >= 0 ? a->animSeedFrame : 0) : a->animStatic;
  return a->animGen;
}

// The move-anim selector (C0/5614 -> C0/5654-569C) rewrites the lead PC's $1680 anim mode every frame while the
// player has control (idle 0, walk 1, run 6), so a shape a script set on the lead (op 0xAC, $1680 = $FF) does not
// survive once control returns. The host calls this each free-roam frame so the VM actor tracks the controller.
void CtSceneSetActorAnim(CtScene* sc, int i, int mode, int index) {
  if (i < 0 || i >= sc->nobj) return;
  CtVmActor* a = &sc->actors[i];
  if (a->animMode == mode && a->animIndex == index) return;
  a->animMode = mode; a->animIndex = index; a->animGen++;
}

// C0/1ADF, the decision box's cursor arm, in C0/1927's slot every frame while $0162 != 0: 1 = requested (the press
// is eaten), 2 = live (a new Up / Down moves $0163 between $0164 and $0165, Confirm held -> 3), 3 = confirmed ($0166 :=
// $0163). padNew / padHeld: the decoded words $F6 | $F7 << 8 and $F8 | $F9 << 8. textbox.md.
void CtSceneDecisionInput(CtScene* sc, uint16_t padNew, uint16_t padHeld) {
  if (!sc) return;
  Mem* m = sc->mem;
  int d = ram8(m, FR_DECISION_STATE);
  if (d == 0) return;                                        // 1929 BEQ ->192E: not a decision frame
  if (d == 2) {                                              // cursor live
    int c = ram8(m, FR_DECISION_CURSOR_LINE), first = ram8(m, FR_DECISION_FIRST_LINE), last = ram8(m, FV_DECISION_LAST_LINE);
    if (padNew & 0x0400) { setRam8(m, FR_DECISION_CURSOR_LINE, (uint8_t)((c + 1 > last) ? first : c + 1)); return; }   // 1AE7 LDA $00F7 / BIT #04 -> 1B19
    if (padNew & 0x0800) { setRam8(m, FR_DECISION_CURSOR_LINE, (uint8_t)((c == 0 || c - 1 < first) ? last : c - 1)); return; }   // 1AEE BIT #08 -> 1B29
    if (padHeld & CT_PAD_CONFIRM) setRam8(m, FR_DECISION_STATE, 3);   // 1AF2 LDA $00F8 / BIT #80 / 1AF9-1AFB: the level, not a new press
    return;                                                  // 1B18 RTS
  }
  if (d != 1) {                                              // 1AFE: $0162 == 3, retire the cursor
    int c = ram8(m, FR_DECISION_CURSOR_LINE);
    if (!(c & 0x80) && c != 4) { setRam8(m, FV_DECISION_RESULT_LINE, (uint8_t)c); setRam8(m, FR_DECISION_CURSOR_LINE, 4); }
  }
  if (padNew & CT_PAD_CONFIRM) { setRam8(m, FR_TEXTBOX_WAIT, 0); setRam8(m, FR_TEXTBOX_WAIT + 1, 0); }   // 1B0C LDA $00F6 -1B16: the press is spent
}

// Pick option N (0-based among the option lines) in a decision box. The script's result ($7F0A80,X, which op
// 0x1A branches on) is the cursor's line ($66, over $64..$65; C0/36CC), not a 0-based index, so line = first
// option line ((operand2 >> 2) & 3) + N.
void CtSceneChoose(CtScene* sc, int option) {
  int line = option + (sc->tbOpt >= 0 ? (sc->tbOpt >> 2) & 3 : 0);
  // Park the cursor on that line ($0163) and raise the confirm ($0162 = 3, C0/1AFB), the same confirm the A
  // press raises. The cursor arm (CtSceneDecisionInput) then does C0/1AFE ($0166 = $0163, $0163 = 4) and the
  // box machine's state 7 sees the 3 and closes.
  if (ram8(sc->mem, FR_DECISION_STATE) != 0) {
    setRam8(sc->mem, FR_DECISION_CURSOR_LINE, (uint8_t)line);
    setRam8(sc->mem, FR_DECISION_STATE, 3);
  }
  // The result is written on the completion visit, not here: C0/365D (and C0/36C6 / C0/36FA) is `LDA #00 /
  // STA $7F0A00,X / LDA $66 / STA $7F0A80,X / STZ $62 / ... SEC / RTS`, the arm that advances the IP.
  // C0/1FDD reads $7F0A80,X while the box is still alive.
  sc->tbPendChoice = line;
  CtSceneAdvance(sc);                                 // the decision ops park on the same $0129 gate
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
