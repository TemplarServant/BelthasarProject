// battle_script_priv.h -- what battle_script.c and the files cut from it share and nothing else reads.
#ifndef CT_BATTLE_SCRIPT_PRIV_H
#define CT_BATTLE_SCRIPT_PRIV_H
#include <stdint.h>
#include "battle_module.h"

// ---- Battle action script interpreter (C1/4CA2; disasm/notes/battle_enemy_anim_script.md) ----
// Up to 16 tracks, one opcode per track per frame unless the handler sets the continue flag $A00F (C1/4CD7), which
// battleAscOpFree reads from the ROM. The loader C1/4562 walks the header mask MSB-first (bit 15 = track 0); the
// track index is also the C1/762E resolver role `$A014,X` (CC/F156-F1E6); tracks >= 8 are effect objects
// ($A2B6/$AB5F). It runs enemy actions and PC techs, items and physicals (bank CE scripts, C1/432C;
// battle_pc_physical_script.md); the pose engine (C1/423A + C1/424C) below gives each one-shot its duration.
#define ROM_ANIM_SPEED_TBL 0x0CF4BCu /* CC/F4BC[op-8]: the move SPEED ops 08-0F select (C1/4F54) */
#define ROM_ANIM_RATE_TBL  0x0CF5BCu /* CC/F5BC[op-8]: its rate divider half -> $A2FE / $A309 (C1/4F54) */
// One visit of a track's op: the op at `ip`, its class, its length and its first two operands; and what the visit says back.
typedef struct CtAscVisit {
  int rel, t, tr;                       // the action's frame; the track; CT_BATTLE_ASCTRACE is on
  const uint8_t* rom; long romLen;
  uint32_t ip; int op, cls, len, a1, a2;
  int adv, isFree;                      // 0: the op stays (the cursor does not move) | the op costs the frame ($A00F clear)
} CtAscVisit;

// battle_script.c
int battleAscA9Revisit(CtBattleHost* h, int t, int rel, int tr);
// battle_script_place.c
void battleAscGetPos(const CtBattleHost* h, int t, int* x, int* y);
void battleAscFootMark(const CtBattleHost* h, int c);
void battleOamHopBefore(const CtBattleHost* h, int c);
extern uint8_t gFxPosScript;
extern int gFxPreX[8], gFxPreY[8];
void battleFxPosScriptMark(const CtBattleHost* h, int t);
void battleAscSetPos(CtBattleHost* h, int t, int x, int y);
void battleAscFwdService(CtBattleHost* h, int t, int rel, int tr);
int battleAscRoleOf(const CtBattleHost* h, int k);
int battleAscResolve(CtBattleHost* h, int self, int mode, int* gx, int* gy);
void battleAscSetFacing(CtBattleHost* h, int cmb, int facing);
int battleAscFaceMode(CtBattleHost* h, int mode, int sx, int sy);
void battleAscQuarterGoal(int lx, int ly, int* gx, int* gy);
void battleAscSlideArm(CtBattleHost* h, int t, int gx, int gy);
void battleAscHopArm(CtBattleHost* h, int t, int lx, int ly, int gx, int gy, int mm, int down);
void battleAscSlideStep(CtBattleHost* h, int t);
// battle_script_movers.c
void battleAscTeleportList(CtBattleHost* h, int x, int y);
int battleAscCmbs(const CtBattleHost* h, int t, int* out);
void battleAscSlideArmList(CtBattleHost* h, int gx, int gy);
void battleAscOffsetMirror(CtBattleHost* h, int c);
void battleAscOrbitCmbArm(CtBattleHost* h, int c, int A, int* B, int C, int mode);
unsigned rd16(const uint8_t* s, int a);
void wr16(uint8_t* s, int a, unsigned v);
void battleLaw6671(uint8_t* s, int lx, int ly, int gx, int gy, unsigned* sx, unsigned* sy);
int battleLaw65BA(uint8_t* s, int lx, int ly, int gx, int gy, unsigned* ux, unsigned* uy);
void battleLaw7313(uint8_t* s, int speed);
int battleOp15TurnDir(int head, int bear);
void battleEffectMoverFrame(CtBattleHost* h);
void battleOrbitTrace(CtBattleHost* h);
void battleM4Trace(CtBattleHost* h);
void battleAscMoverFrame(CtBattleHost* h, int rel, int tr);
// battle_script_anim.c
void battleAscPoseArm(CtBattleHost* h, int cmb, int anim, int mode);
void battleAscPoseTick(CtBattleHost* h);
void battleTrailRecord(CtBattleHost* h);
void battleTrailCompose(CtBattleHost* h);
void battleAscFlashOn(CtBattleHost* h, int t, int k, const uint8_t* rom, long romLen);
void battleAscFlashOff(CtBattleHost* h, int t);
void battleFxObjArm(CtBattleHost* h, int o, int k, int mode);
void battleAscHeadMirror(CtBattleHost* h, int t);
void battleFxObjFollow(CtBattleHost* h, const uint8_t* links);
void battleFxObjService(CtBattleHost* h);
void battleFxPalCycleService(CtBattleHost* h);
// battle_script_ops.c
void battleAscOp(CtBattleHost* h, CtAscVisit* av);
#endif
