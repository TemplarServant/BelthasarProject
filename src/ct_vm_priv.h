// ct_vm_priv.h -- ct_vm.c's private model, shared by the ct_vm*.c files only (D8): the WRAM image `Mem`, its
// accessors, the scheduler slot `CtSS` and `struct CtScene`. Not for the host or the harness (they use ct_vm.h).
#ifndef CT_VM_PRIV_H
#define CT_VM_PRIV_H
#include <stdint.h>
#include <stddef.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "menu_ram.h"
#include "move.h"

// Script memory: global $7F0000, local $7F0200, system $7E0000; one CtWram for the whole process (a location change
// never wipes it, disasm/notes/wram_lifetime.md sec. 1). The field order matters: a flat 128 KB image ($7E at [0,
// 0x10000), $7F at [0x10000, 0x20000)), the index wmIndex() uses; world.c reads bank $7F as `ram + 0x10000 + pc`.
typedef struct CtWram {
  uint8_t s[0x10000];    // $7E:0000-FFFF   (and the flat base of the image)
  uint8_t g[0x200];      // $7F:0000-01FF   -- the story flags,      flat +0x10000
  uint8_t l[0x200];      // $7F:0200-03FF   -- the script locals,    flat +0x10200
  uint8_t hi[0xFC00];    // $7F:0400-FFFF   -- the rest of bank $7F: the world's script blob, the
} Mem;                   //                    sprite-gfx heap, everything C0/58CA's clear covers
// Compile-time proof of the two offsets the overworld depends on.
typedef char ct_wram_layout_assert[
  (offsetof(Mem, g) == 0x10000 && offsetof(Mem, l) == 0x10200 && sizeof(Mem) == 0x20000) ? 1 : -1];
#define GLB 0x7F0000u
#define LOC 0x7F0200u
// The 24-bit address of a byte a *_ram.h names: the names are offsets into that image, $7F:0000 at 0x10000.
#define WRAM_AT(o) (0x7E0000u + (uint32_t)(o))

static inline int r8(Mem* m, uint32_t a) {
  if (a >= 0x7E0000 && a < 0x7F0000) return m->s[a - 0x7E0000];
  if (a >= 0x7F0000 && a < 0x7F0200) return m->g[a - 0x7F0000];
  if (a >= 0x7F0200 && a < 0x7F0400) return m->l[a - 0x7F0200];
  if (a >= 0x7F0400 && a < 0x800000) return m->hi[a - 0x7F0400];   // the rest of bank $7F
  return 0;
}
// Linear index over the modelled image: [0,0x10000) = $7E, [0x10000,0x10200) = $7F0000,
// [0x10200,0x10400) = $7F0200. It is also the offset into the oracle's 128 KB WRAM buffer, so one
// index serves both sides.
#define WM_LEN 0x10400
static inline int wmIndex(uint32_t a) {
  if (a >= 0x7E0000 && a < 0x7F0000) return (int)(a - 0x7E0000);
  if (a >= 0x7F0000 && a < 0x7F0200) return 0x10000 + (int)(a - 0x7F0000);
  if (a >= 0x7F0200 && a < 0x7F0400) return 0x10200 + (int)(a - 0x7F0200);
  return -1;
}
extern uint8_t gWmMask[WM_LEN];    // (ct_vm.c) bits WE claim to own
extern int gWm, gWmDropped;
extern int gVmTick;                // (ct_vm.c) trace timestamps
extern int gAheadSpec;             // (ct_vm.c) the pass runs on a copy (CtSceneHdmaAheadFrame)
extern const uint8_t* gRomImg; extern long gRomImgLen;   // (ct_vm.c) CtSceneSetRomImage
static inline void w8(Mem* m, uint32_t a, int v) {
  v &= 0xFF;
  if (a >= 0x7E0000 && a < 0x7F0000) m->s[a - 0x7E0000] = v;
  else if (a >= 0x7F0000 && a < 0x7F0200) m->g[a - 0x7F0000] = v;
  else if (a >= 0x7F0200 && a < 0x7F0400) m->l[a - 0x7F0200] = v;
  else if (a >= 0x7F0400 && a < 0x800000) { m->hi[a - 0x7F0400] = v; return; }   // the rest of bank $7F
  else { if (gWm) gWmDropped++; return; }   // outside the image: dropped, and counted
  if (gWm) { int i = wmIndex(a); if (i >= 0) gWmMask[i] = 0xFF; }   // a byte store claims the byte
}
static inline int r16(Mem* m, uint32_t a) { return r8(m, a) | (r8(m, a + 1) << 8); }
static inline void w16(Mem* m, uint32_t a, int v) { w8(m, a, v & 0xFF); w8(m, a + 1, (v >> 8) & 0xFF); }
// The same of a byte or word a *_ram.h names: `o` is the name, plus an index into it (WRAM_AT where the address is kept).
// Macros, not functions: one more inline level moves gcc's inlining, and a naming step must leave the objects as they were.
#define ram8(m, o)         r8((m), WRAM_AT(o))
#define ram16(m, o)        r16((m), WRAM_AT(o))
#define setRam8(m, o, v)   w8((m), WRAM_AT(o), (v))
#define setRam16(m, o, v)  w16((m), WRAM_AT(o), (v))

// ---- Live scene scheduler's slot ----
typedef struct { int addr; int ret[8]; int prio, dc, tb;
                 int waitObj, waitPrio, nm, callAddr; } CtSS;  // addr<0 = idle (the ROM's op 00 park at level 7).
                                                     // waitObj / waitPrio / callAddr: unused since the call
                                                     // ops run on WRAM (the latch $7F0980,X; vmSchedOp), kept
                                                     // for the debug savestate's raw layout.
                                                     // nm = blocked on a name-entry screen (op 0xC8)

struct CtScene {
  uint8_t* raw; int rawLen, nobj, header, blen;
  const uint8_t* body;
  Mem* mem;        // not owned unless ownMem; see CtSceneCreateIn
  int ownMem;
  CtVmActor actors[64];
  CtSS st[64];
  double fxUnused[64], fyUnused[64], mxUnused[64], myUnused[64];   // (the position is $1800 / $1880,X: vmPosX / vmPosY; the
                                              // step's velocity is $1900 / $1980,X)
  int mspd[64], coll[64], collMap[64], c1C81[64];  // unused: the speed is $1A00,X, the collision gates $1C80,X and
                                              // the snap byte $1C81,X, in `mem`; kept so the debug scene states
                                              // (CtSceneSaveState) keep their layout
  int touchHit;                               // $01EB, the touch hit latch: C0/881E resets it to 0x80 every
                                              // frame, the C0/9923 proximity scan stores the hit actor's index,
                                              // op 0xB0's lead branch (C0/3054) consumes it and fires C0/3154.
                                              // -1 = 0x80. Set by the host (CtSceneSetTouchHit): the scan runs
                                              // on the player side before the event VM, as in C0/881E.
  int blockCtr_UNUSED;                        // unused; the ROM's $F8 lives at $7E01F8 (C0/ACFD draws it)
  void* tileHookUnused[2];                    // unused (the walls are $7E7040's, C0/ACFD)
  int cyclesUnused[64], hasTask[64];          // (the step ticket is $1A01,X)
                                              // hasTask = a per-PC walk target, checked every frame by
                                              // run_tasks (as the ROM's walk blocks on $7F03FC every frame),
                                              // so a follower stops the moment it enters the target tile.
  // The camera (field_camera_unification.md part G): the VM keeps the DP=$1D00 scroll every frame via CtSceneCameraTick
  // (99DE gate -> 91AC seek/auto -> 93E1 commit). This frame's input from field.c (CtSceneCameraInput): camReqX/Y = the
  // post-collision scroll request (881E's $1D2E/$1D30), camLeadX/Y = the lead's foot position before the host moves it.
  int camReqX, camReqY, camLeadX, camLeadY, camHaveLead;
  int camAutoWarned;                          // one-shot log guard for the dormant $01BC auto-scroll (open)
  uint8_t atB0[64];                           // this object's visit last ran op 0xB0 (C0/3002, where the lead's
                                              // C0/9E84 runs) -- CtSceneActorAtB0
  int modeUnused[64];                         // (the move mode is $1100,X: vmMode)
  int b00[64];                                // unused: the step's latch is $7F0B00,X; read only to load a debug
                                              // state older than v6 (CtSceneLoadState)
  int vecMove[64];                            // 1 = the active move is a vector move (op 0x9C/0x9D): the ROM
                                              // handler has no C0/5614 re-anim, so the actor slides in its
                                              // current pose and the renderer must not play the walk cycle
  int moveAngleUnused[64];                    // unused, as the other *Unused members: kept for the debug scene
                                              // states' layout
  // Party conga line: the ROM's velocity ring at the ROM's addresses (disasm/notes/party_follower_ring.md): the rows
  // $7F:0C00-0F00, write head $7E:01AB, read cursors $7E:01AC (member 2) and $7E:01AD (member 3), chained. The PC loader
  // clears all three. The host fields below are what the ROM keeps elsewhere or render state:
  int folLeadP[2], folLeadSeen;               // the lead's last-pushed 12.4 position: the push is gated on the
                                              // lead having moved, which is not the threshold's $1D32|$1D33 test
                                              // (see the push in CtSceneUpdateFollowers)
  int folMoving[64];                          // 1 = the follower stepped this frame (drives its walk anim)
  int folRoamPrev[64];                        // was this follower roaming last frame? (1 at init/placement so
                                              // a follower that roams from the start is not treated as a resume)
  int regroupFollowers;                       // unused; kept so the debug scene states (CtSceneSaveState)
                                              // keep their layout
  struct { int active, start, span, rate, ctr, phase; } palRot[64];  // op 0x88 cmd 0x20, palette rotation
                                              // (the Telepod swirl): rotate `span` sprite-palette colours from
                                              // `start` by one every `rate` frames (slot $0520, C0/4926)
  struct { int start, n; uint16_t bgr[16]; } palBlob[64];  // op 0x88 cmd 0x80+, blob: overwrite `n` BGR555
                                              // palette colours from `start` (= cmd low nibble)
  int irisState;               // $39: 0 = idle, 1 = opening (op 0xFF 0x90), 2 = closing (op 0xFF 0x91). Its
                               // own state machine, independent of the swirl's op-0x88 colorFx.
  int textbox;                 // 1 = a dialogue box is up (blocks the showing object)
  int tbCloseArmed;            // C0/2081 set $0129 = 0x0D this frame; C0/2032 runs from the next
  int tbPageArmed;             // C0/2086 set $0129 = 8 this frame (a pressed page); C0/1FB4 runs from the next
  int tbPendChoice;            // a decision box's picked line, held until the op's completion visit
                               //   writes it into result (C0/365D) -- see CtSceneChoose
  int tbTable, tbIndex;        // current dialogue string-table file-addr + string index
  int tbTableAtShow;           // table snapshot taken when the box first shows (op time, not display)
  int tbChoice, tbObj;         // 1 if the open box is a decision/choice box; the object that opened it
  int tbOp;                    // the opening opcode (0xBB auto / 0xC1 top / 0xC2 bottom / 0xC0,C3,C4 choice)
  int tbOpt;                   // decision op operand2: $64=(>>2)&3 first option line, $65=&3 last (-1 = none)
  int c8Unused[6];             // unused (op 0xC8's request lives in WRAM now: $0125, $0117 bit 6); kept so the
                               // debug scene states (CtSceneSaveState) keep their layout
  int warpReq;                 // op 0xFF operand $80-$8F: the bank-$FD gate warp (C0/3FE4-3FFC)
  int ffFade;                  // op 0xFF < $90: 1 = its own fade loop (C0/3FC1-3FD1) took its first `DEC $19` in the
                               //   op's frame -- the host runs the rest before the jump (CtSceneFfFading)
  int rebootReq;               // op 0xDF/0xE1 (C0/3B98/3B4B): 1 = staged, the machine waits for the vblank and
                               //   reboots through C0/0000; 3 = op FF 96 (C0/4181): the same wait, then the reset
                               //   entry FD/C000; 2 = the host took it. Either way the main loop is dead.
  int seqReq;                  // op 0xFF operand < $80: a $C3 special sequence was requested
                               //   (2 = the title screen). The script never resumes.
  int seqHas;                  // 1 = seqReq holds a request. Needed because the operand can be 0
                               //   (`FF 00` asks for table entry 0, the race; sequence_table.md
                               //   sec. 7.1), and the scene is zero-initialised, so -1 cannot be
                               //   the "none" sentinel.
  int tcQ[16][8]; int tcN;     // scripted tile copies for the host: sl,st,el,eb,dl,dt,flags (ctTileCopyQueue)
  // The song-upload freeze (song_load_freeze.md sec. 6): a sound op's `JSL $C7:0004` is synchronous, so the tick suspends
  // after the posting visit and resumes, with the same queue, in the frame the JSL returns in. The runner's raster gate
  // C0/5A5D (`CMP $69`) reads the fixed virtual beam V = 0 (docs/DECISIONS.md), so the return frame runs the rest of the
  // queue.
  int sndWait;                 // frames still to lose before the resume tick
  int sndResumeN;              // the queue index to resume at
  int sndPosted, sndFreezeFrames, rasterLine;   // per-visit: a priced post happened; frames it cost; the line it returned on
  int sndEndLine, sndFrozenTick;   // the resume line; this tick returned early (the host's per-frame legs must not run)
  int head117Set; uint8_t head117;  // $0117 as C0/0C76 read it at the frame's head (CtSceneHeadLatch), for the drain
  int exitCommitted;                // C0/0C9A committed the pending change: the main loop is left (CtSceneExitCommit)
  uint8_t sndElig[64];         // the suspended tick's eligibility snapshot
  uint8_t sndOrder[64]; int sndNq, sndResumeObj;   // ...its queue order, and the object whose visit the JSL interrupted
  // The tail overrun (song_load_freeze.md sec. 6). The main loop syncs on the NMI with clear-then-wait semantics
  // (C0/EC60), entered after the frame's legs, so one more frame is lost when `return line + SND_TAIL_LINES >= 225`.
  // SND_TAIL_LINES = 61, the normal tail measured on the gate cutscene; the legs' real cost varies, so returns near
  // the boundary can go either way.
  int sndPostResumeFreeze;     // the tick after the resume is lost too (the tail overran the NMI)
  int sndOpAddr, sndSavedAddr; // the posting op's address, and the ip the op advanced to: the ROM stores the
                               // object's ip when the visit ends (after the JSL returns), so for the frames
                               // lost its ip still reads the op's own address
  // The $0117 bit-5 service, C0/1770-188B (disasm/notes/field_tile_copy_e5.md), holds the main loop for several frames in
  // its own EC60 waits and no WRAM byte records where it is, so the port keeps it here: 1 = the align loop C0/1781-178E, 2
  // = the style branch's frames (C0/179A on $0145), 3 = the frame the branch returns into (C0/00A7 on).
  int xfer, xferStyle, xferStep;
  int xferOp[7];               // $013E-$0144 as C0/1790's AF4E used them (the style frame's upload redraws that rect)
  int xferNmi46;               // $0146 was set by a style step: the next NMI (C0/EAD1) clears it
  int bgD2x, bgD2y, bgD3x, bgD3y;  // BG2/BG3 build origins minus BG1's (render model; see CtSceneLayerOffsets)
  int explore;                 // op 0xE3: 0 = player control locked (cutscene), 1 = free
  int moveLock;                // $0162 != 0: the player movement controller (C0/881E, which also runs the
                               // party trail) is locked even when explore/$011F is 1 (e.g. $0162 = 0x80)
  uint16_t btnHeld;            // $00F2 held joypad (A=0x80 X=0x40 L=0x20 R=0x10 B=0x08 Y=0x04 Sel=0x02
                               // St=0x01). Ops 0x34-0x39 (C0/66C6+) read the WRAM byte; this copy is
                               // --vmdiff's CtSceneSetButtons bookkeeping.
  uint8_t btnPrev;             // last frame's $00F2, so CtSceneSetButtons can derive the
                               // newly pressed $00F0 that ops 0x3F-0x44 latch and consume.
  int bright, brightTarget;    // op 0xF0 screen fade: 0..15 (INIDISP); armed fades step +-1/frame,
                               // holding while tile copies are pending
  int loadFadeIn;              // the host is inside the location load's fade-in ramp, C0/2848 (called once
                               // from C0/0094, between the load and the first main-loop frame). Its body is `INC $19 / [STZ
                               // $1F] C0/881E / C0/00BF / C0/EC60`: the 00BF legs and none of the main loop's own
                               // (field_load_fade_in.md).
  int locChange;               // the pending change committed (C0/0C9A, CtSceneExitCommit): the main loop
                               // has left for C0/0000 and the host loads $0100. Only the commit raises it;
                               // op 0xDD/0xDE (C0/3B1B) write $0100-$0104 and move nobody (see the op).
  int lcLoc, lcX, lcY, lcFacing;  // destination location id (word&0x1FF), tile x/y, facing 0-3
                               // (= (hibyte>>1)&3: LDA $DA / LSR / AND #$0F -> $04)
  int lcStyle;                 // always 0 (read back from the committed words).
                               // Op 0xE0 (C0/3AB7), the fade variant, stages into $0112-$0116, latches
                               // $0117 bit7, arms the $0119 = 0x0F fade counter and parks its object on the
                               // op; the CtSceneTick drain (C0/0C8A) counts $0119 down and raises locChange
                               // at 0.
  int playerLoaded;            // 1 iff some object's init loads a PC. The ROM keeps the lead's object
                               // offset in $0197 and leaves it at 0x80 when no object loads one (e.g. the
                               // monster-only cutscene maps 92 and 240). playerObj still falls back to 1 so
                               // every PC_i = playerObj+i reference stays in range; this flag tells the
                               // renderer whether there is a player at all.
  int playerObj;               // cached lead-PC object index (op 0x57 slot 0). The party loads into
                               // consecutive objects from here (PC_i = playerObj+i); the renderer draws
                               // this object as the player.
  int rgBase;                  // body offset of the ROM's battle-return regroup block (ct_regroup.h ctRegroupReturn,
                               // C0/5CEC's copy at $7F3700 = IP 16FF). The post-victory resume (CtSceneBattleReturn)
                               // and op 0xDA VM-CALL each follower onto it; its 0x95 walk-to-lead + 0x71/0x12
                               // barrier + E3 01 restore control. -1 = none.
  int d9Base;                  // body-offset of op 0xD9's first walk program ($7F3720 = IP 171F; slot k at +0x20*k).
};

// The move mode `$1100,X`, the key of the per-frame dispatch C0/A819: 0 the lead, 1 / 2 the followers, 3..6 scripted (AA07),
// 7 the camera's window only (A947), bit 7 removed or not in the party. (CtVmActor.moveMode is unused.)
static inline int vmMode(const CtScene* sc, int n) { return sc->mem->s[FV_OBJ_STATE + n * 2]; }
// The position `$1800,X` / `$1880,X` (12.4), in pixels: signed, since a figure that walks out past the room's first tile has
// the word FFxx. What a caller sets is
// cut to sixteenths.
static inline double vmPosX(const CtScene* sc, int n) { const uint8_t* p = sc->mem->s + MR_FIELD_OBJ_X + n * 2; return (int16_t)(p[0] | p[1] << 8) / 16.0; }
static inline double vmPosY(const CtScene* sc, int n) { const uint8_t* p = sc->mem->s + MR_FIELD_OBJ_Y + n * 2; return (int16_t)(p[0] | p[1] << 8) / 16.0; }
static inline void vmPosSetX(CtScene* sc, int n, double x) { setRam16(sc->mem, MR_FIELD_OBJ_X + (uint32_t)n * 2, (int)(x * 16.0) & 0xFFFF); }
static inline void vmPosSetY(CtScene* sc, int n, double y) { setRam16(sc->mem, MR_FIELD_OBJ_Y + (uint32_t)n * 2, (int)(y * 16.0) & 0xFFFF); }

// ---- ct_vm.c's per-pass state the ct_vm*.c files share ----
extern uint8_t g_ranB0[64], g_landedB0[64];   // op 0xB0 / 0xAF dispatched / landed on in this frame's pass
extern int g_leadTk;                          // the lead's step ticket (C0/3040)
extern int g_folPushed; extern uint8_t g_folInl[64];   // the followers' ring
extern int g_daRingPend, g_daObj, g_daSaveIdx; extern uint8_t g_daPreAC, g_daPreAD, g_daSave[3];   // op 0xDA's ring reset
void ctAnimSyncActor(CtVmActor* a, const uint8_t* w, int x);
extern int gHdmaBuilt;                        // the tables in $7F are a builder's (CtScenePubCounter)
int legsOn(void);                             // the frame legs switch (frame_wiring.md)
int opLen(const uint8_t* b, int o);         // an op's length at b[o]
extern int gDrawGraded, gDrawTotal;         // (ct_vm_bridge.c) the draw grade's counters
extern int gE0CWait;                        // C0/21E1's entry 0C (C0/264F) waits
extern int gTbResumeArmed;                  // the box machine's resume
int palAllocScan(Mem* m, int objX, int lo, int end);   // C0/7170's scan
extern const uint8_t* gEnemyRecTab; extern int gEnemyRecLen;   // the enemy records (CtSceneSetEnemyRecTable)
int vmSlotTarget(Mem* m, int op, int n);    // the party-slot indirection (ctVmPartySlotTarget)
extern uint8_t gUnplMover[64];              // (ct_vm_mover.c) a mover no script placed
void ctTileCopyQueue(CtScene* sc, int sl, int st, int el, int eb, int dl, int dt, int flags);   // op E4/E5's copy queue
extern int gObjSlotCalls;                   // (ct_vm_frame.c) obj0 slot-1 runner calls
#define CTW_IPOFF(sc) ((sc)->header)                // body addr  <-> raw $1180 IP (opcode at $7F2001+IP)

#endif
