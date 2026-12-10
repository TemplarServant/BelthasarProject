// battle_internal.h - state and helpers of battle.c that the battle module's other files use. Private to the module.
#ifndef CT_BATTLE_INTERNAL_H
#define CT_BATTLE_INTERNAL_H
#include <stdio.h>
#include <stdint.h>
#include "battle.h"
#include "battle_rom.h"

extern uint8_t* gRom;
extern long gRomLen;

int battleBlock(int idx);
int battleRngBase(uint8_t* s, const uint8_t* rom, int maxv, int base);
int battleRng(uint8_t* s, const uint8_t* rom, int maxv);
int battleLeadPc(const uint8_t* s);
int battleAlive(const uint8_t* s, int idx);
long aiFlat(int ptr16);
void battleTechParticipants(uint8_t* s, const uint8_t* rom, int id);
void battleAiActionHeader(uint8_t* s);
int battleMul16(uint8_t* s, int c);
int battleAtan2(int D3, int D4, int D5, int D6);
int battleTrigMul(int angle, int scale);
void battleMoveArm(CtBattleHost* h, int slot, int mode, int tgtCmb);
int battleDeadFlagOne(uint8_t* s, int i, int lifeline);

// ---- shared with battle_fx.c ----
// ---- PC tech moves ----
// A PC tech's moves are battleAscTick's, as an enemy's are: the ROM's move ops split on the track, never on who
// the combatant is (C1/5135, C1/6299), so a PC caster and a co-actor move exactly as an enemy does.
#define ROM_CE_BASE      0x0E0000u   /* bank CE, flat file offset */

// ...and the frame the effect load stages its background programs (CD/0F2C -> CD/0D53 -> CD/15D5, `$CA32 = 1`).
// It is counted from the other end: the load is C1/4857's `JSL CD0018`, and between its return and the script's
// first op the prologue spends twelve C1/007E waits -- C1/485B, C1/4864, C1/488D, the eight `JSR C1/4943` at
// C1/489B..48B0 and the loop entry C1/40B0 (the waits the pre-roll comment above counts). So the arm lands at
// pre-roll - 12 for every action whose config asks for the load ($987C != FF, C1/4850).
#define CT_FX_LOAD_TO_FIRST_OP 12

#define ROM_FX_PROGRAM_TBL     0x116240u   /* D1:6240[fx*4]: two background-program ids + two palette ids (CD/0F4F, CD/1006) */

#define ROM_FX_LAYOUT_ROW      0x11A233u   /* D1:A233[fx*6]: $C9FC..$CA01 -- block count/flags, sheet base, layout index, rows (CD/11B8) */

#define ROM_FX_LAYOUT_PTR      0x11A575u   /* D1:A575[i*2]: a tile-block layout's bank-D1 pointer (CD/10AB) */

#define ROM_FX_COL_TBL         0x0EF046u   /* CE:F046[col]: a block column's byte offset in its row (CD/10FE) */

#define ROM_FX_BIT_TBL         0x0EF03Eu   /* CE:F03E[b]: the single-bit masks of CD/115E */

#define ROM_FX_TILEATTR_TBL    0x0FE200u   /* CF:E200[$73 + tile>>4]: the sheet's per-tile palette-bit masks (CD/116C) */

#define ROM_FX_PAL_TBL         0x116002u   /* D1:6002[id*8]: three CGRAM words (CD/1013, CD/103B) */

#define ROM_FX_SHEET_VRAM      0x0EEFF2u   /* CE:EFF2[i*2]: the four sheets' VRAM word addresses 5000..5600 (CD/0FC8) */

#define ROM_FX_ATAN_TBL        0x00F300u   /* C0:F300[(|dy|&~7)*4 + |dx|>>3]: the angle table of CE/E85B */

#define ROM_FX_TRIG_TBL        0x0EF48Eu   /* CE:F48E[a]: the magnitude table of CD/3BFD */

#define ROM_FX_PALREC_A        0x0EF0E6u   /* CE:F0E6[$53&F0]: fade record A's bytes 1-8 (D1/F754) */

#define ROM_FX_PALREC_B        0x0EF0EEu   /* CE:F0EE[$53&F0]: fade record B's bytes 1-8 (D1/F75B) */

#define ROM_FX_PALTICK_TBL     0x0EF126u   /* CE:F126[($54&38)>>1]: A tick, A period, B tick, B period (D1/F789) */

#define ROM_FX_PALSTEP_TBL     0x0EF146u   /* CE:F146[($54&38)>>2]: A step, B step (D1/F7AC) */

#define ROM_FX_WINPORT_TBL     0x0D38AAu   /* CD:38AA: the four window-buffer line bases C161 C163 C4E1 C4E3 (CD/38D1) */

#define ROM_FX_PROGRAM_PTR     0x11646Cu   /* D1:646C[id*2]: a program's bank-D1 pointer (CD/15DC) */

#define ROM_FX_OBJSLOT_TBL     0x0D2A42u   /* CD/2A42[k]: the objslot record offsets from $0550 (op 8E, CD/29ED) */

#define ROM_D1_ANIM_WORD_TBL   0x110060u   /* D1:0060[$987E*2] -> $987F (C1/45F3) */

#define ROM_CD_ANIM_WORD_TBL2  0x0D692Cu   /* CD/692C[$9881*2] -> $9882 (C1/45FF) */

#define ROM_CD_ANIM_WORD_TBL3  0x0D656Eu   /* CD/656E[$9884*2] -> $9885 (C1/460B) */

#define ROM_BANK_D1            0x110000u

#define ROM_OBJSHEET_WORDS     0x0FA000u   /* CF:A000[X*64 + t*2]: an OBJ effect sheet's 32 tile words (CD/137C, CD/13AD) */

#define ROM_OBJSHEET_PALQ      0x0FE000u   /* CF:E000[X*2]: the sheet's palette-quadrant word (CD/1383 -> $CC9D/$CC9F) */

#define ROM_OBJSHEET_POOL      0x100000u   /* D0:0000 + ((w & 1FFF) << 3): a pool tile, 16 or 24 bytes (CD/1488, CD/152E) */

#define ROM_OBJSHEET_MASK      0x0D1300u   /* CD:1300[q*2]: 0000 00FF FF00 FFFF, the plane 2/3 masks (CD/13A7) */

#define ROM_OBJSHEET_VRAM      0x0D1308u   /* CD:1308[i*2]: the six sheets' VRAM word addresses 0C00..1600 (CD/1344) */

#define ROM_FXFRAME_BASE       0x0CF7C0u   /* CC:F7C0[f*2]: frame f's offset in $7E:4500, C0 bytes a frame (C1/4952) */

#define ROM_FXFRAME_GRID       0x0CF820u   /* CC:F820[i]: 00 10 .. 70, a cell's x (its column) and y (its row) (C1/49B6) */

#define ROM_FXFRAME_ONECELL    0x1150A2u   /* D1:50A2[i*6]: the tile and attribute of the one-cell records $5D00 (C1/48C5) */

#define ROM_ENEMY_TEC_WORD_TBL2 0x0D6A2Cu  /* CD/6A2C[$9881*2] -> $9882 for an enemy tech (C1/46D7) */

#define ROM_ENEMY_TEC_WORD_TBL3 0x0D666Eu  /* CD/666E[$9884*2] -> $9885 for an enemy tech (C1/46E3) */

#define ROM_ITEM_WORD_TBL2     0x0D6C2Cu   /* CD/6C2C[$9881*2] -> $9882 for an item (C1/47B3) */

void battleNmiWaitLine(int b);
int battleIsPc(int idx);
int battleActStage3(CtBattleHost* h);
int battleActLoadWait(CtBattleHost* h);
int battleActPreroll(CtBattleHost* h);
void battleFxAnimTableLoad(CtBattleHost* h);
int battleFleeProgTraceOn(void);
void battleFxSheetBuild(CtBattleHost* h, int X);

// ---- shared with battle_move.c ----
// ---- Sound wire (battle_sfx_ops.md sec. 4). Module-scoped like ct_vm.c's VM sink: battle.c stages the
// $1E00 mailbox and the host performs the `JSL $C7:0004`. ----
#define CT_BATTLE_NL "\n"   /* one place for the trace newline */

extern int gTailPend;
extern int gEarlyDeath[8], gEarlyScan, gCtrStashed;

int battlePresent(const uint8_t* s, int idx);
void battleAtbRearm(uint8_t* s, int idx);
void battleAtbLoad(uint8_t* s, int x);
void battleOpen409C(CtBattleHost* h);
void battleOpenPass40A3(CtBattleHost* h);
void battleTrace(CtBattleHost* h, const char* ev);
void battleEnemyExecute(CtBattleHost* h, int atk, int n, const int* list);
void battleShowRecordsClear(uint8_t* s);
void battleRolesAtOpen(uint8_t* s);
void battlePcAtkArm(CtBattleHost* h);
int battleActionSpan(CtBattleHost* h, int atk, int isTech);
int battleSlotStaged(const uint8_t* s, int slot);
extern uint16_t gOamPosScript;
extern uint8_t gOamPreX[11], gOamPreY[11];   // the feet the compose's copy keeps
extern const CtBattleHost* gOamPreOwner;
extern int gOamPreF;

// ---- shared with battle_formula.c ----
extern uint8_t gDeathScanPend[11];

int battlePcAtkRecord(const uint8_t* s, const uint8_t* rom, int atkCmb, int* type, int* pow);
int battleRngCrit(uint8_t* s, const uint8_t* rom, int maxv);
void battleTypewriterStep(CtBattleHost* h);
void battleIterHead(CtBattleHost* h);
void battleTechTrace(CtBattleHost* h, const char* ev, int seat);
int battleTechCostScale(int acc, int c);
int battleTechCostK(const uint8_t* rom, int id, int k);
void battleMenuPass(CtBattleHost* h, int masha, const char* pass);
int battleDamageFloor(int dmg);
int battleEnemyBonusScale(int stat);
void battleReactiveCounterTick(CtBattleHost* h, int decodeOnly);
void battleRoleVictims(uint8_t* s);
void battleKilledLatchAC5E(uint8_t* s);
void battleDeathScanStores(CtBattleHost* h, int cmb);
void battleDeathPalCopy(CtBattleHost* h, int slot);
void battleRollDrop(CtBattleHost* h, int id);
uint16_t battleW16(const uint8_t* s, int a);
void battlePutW16(uint8_t* s, int a, int v);
int battleRecIndexE89F(uint8_t* s, int y);
void battleStatusStageEBF8(uint8_t* s, int y);
void battleApplySlotsEC7F(CtBattleHost* h);
void battleFxLoadPalArm(uint8_t* s);
int battleFxTeardownDue(const CtBattleHost* h);
int battleFxTeardown(CtBattleHost* h);
int battleFxTeardownAtOpen(CtBattleHost* h);
int battleRuleNmiOnHold(void);

// ---- shared with battle_hud.c ----
// ---- Per-combatant status scan (C1/2F97, battle_status_render.md) ----
// The records CC/F77F {+0 offset from $5E4A + cmb*0x80 (bit 7 = end), +1 mask, +2 iconState, +3 pose class}: the first
// match wins; class 0xFF -> 3; iconState bit 7 -> no icon.
#define ROM_STATUS_SCAN_TBL 0x0CF77Fu

#define ROM_STATUS_ICON_PERIOD 0x0CF5FDu   // the per-handler dwell periods

int battleSelectedEnemy(const uint8_t* s);
void battleTechGreyPass(CtBattleHost* h, int seat, int* rowGrey, int strip);
void battleTechResolve(CtBattleHost* h, int seat);
int battleFightNmiOn(const CtBattleHost* h);
void battleStripNmiUpload(CtBattleHost* h);
void battleStripBoot(CtBattleHost* h);

// ---- shared with battle_script.c ----
#define ROM_CE_SUPER_TBL 0x0E0000u   /* CE/0000[ss*2] = the `1E ss` super table (C1/56CC)  */

extern uint32_t gGatherGen[11];
extern int gBattleSndOn;
extern int gPcTileHeld[3];
extern int gPcTileHeld[3];
extern uint8_t gOamPreShadow[11];
extern CtFxPopup gOamPrePopups[CT_BATTLE_FX_POOL];
extern uint8_t gOamPreX[11], gOamPreY[11];

int battleSfxPostScript(CtBattleHost* h, uint8_t cmd, uint8_t id, uint8_t pan);
void battleSpawnActionPopups(CtBattleHost* h, int set);
void battlePcWalkArm(CtBattleHost* h, int cmb, int gx, int gy);
int battlePcWalkTick(CtBattleHost* h);
int battleSlideArmSteps(int lx, int ly, int gx, int gy, int speed, int* stepX, int* stepY);
int battleAnimOpHandler(const uint8_t* rom, long romLen, int op);
int battleAnimOpLenAt(const uint8_t* rom, long romLen, long ip);
// Opcode class by handler address (opcodes sharing a handler share a class).
enum { ANIM_PASS = 0, ANIM_PAUSE, ANIM_WAIT, ANIM_PLAY, ANIM_SUPER, ANIM_SHOWDMG, ANIM_SYNC,
       ANIM_TRACKEND, ANIM_ENDACT };
int battleAnimOpClass(const uint8_t* rom, long romLen, int op);

// ---- shared with battle_command.c ----
void battleUiBlip(CtBattleHost* h, const char* romSite, const char* pass);
void battleUiBlipDispatch(CtBattleHost* h, int aE, int bE, int upE, int dnE, int lE, int rE, const char* pass);
int battleFirstEnemy(const uint8_t* s);
int battleEnemyList(const uint8_t* s, int* list);
int battleEnemyCursor(const uint8_t* s);
void battleTargetNav(uint8_t* s, int dir);
int battleQueueHead(const uint8_t* s);
void battleQueueBoxMove(uint8_t* s);
void battleCursorCycle(uint8_t* s, int dir);
void battleQueueRemove(uint8_t* s, int seat);
void battleNav(CtBattleHost* h, int seat, int upE, int dnE, int upH, int dnH);
char battleScriptBtn(int p);
void battleItemTrace(CtBattleHost* h, const char* ev);
void battleOpenAction(CtBattleHost* h, int atk, int reactive);
int battleBootIntro(const CtBattleHost* h);

// ---- shared with battle_status.c ----
#define BATTLE_LL_HANDLER 13        /* stActHandler for the revive's action 7A (the status handlers are 0..12) */

#define battleTurnCancel(h, k, dq) battleTurnCancelEx((h), (k), (dq), 0)

// ---- Dead-flag refresh, C1/B223 -> C1/B279 (disasm/notes/battle_crit_beatb_flash.md, battle_status_pipeline.md) ----
// Re-derives each combatant's dead flag (block+0x1D bit 7) from its curHP (block+0x03): living -> B28B / B291; dead or
// hidden -> B2B9-B2D6 ($AEFF := FF), then the PC arm (B2E1, B30F the lifeline, B392) or the enemy tail C1/B3A0. The
// lifeline's stores up to C1/AC57 are here (`ct --sweepdeadflag`); its action 7A and message 9 are the host's.
// Called from C1/8130, C1/8626 and C1/8787. Returns the arm: 0 absent, 1 living, 2 dead-or-hidden PC, 3 dead-or-hidden
// enemy, 4 the lifeline's stores, 5 a lifeline left pending (`lifeline` 0: the boot's early sweep, C1/A452's
// resolver).
#define ROM_CMD_REC_TBL 0x3DA849u   /* FD/A849[cmb*2]: the command record of a seat, $93EE + 7*seat (C1/B2E9, C1/BD03) */

int battleSfxPost(CtBattleHost* h, uint8_t cmd, uint8_t id, uint8_t pan);
void battleQueueRemoveTeardown(CtBattleHost* h, int seat);
int battleDeadFlagSweep(CtBattleHost* h, int from, int cont);
void battleH12TailRest(CtBattleHost* h, int slot);
void battleTurnHandler12(CtBattleHost* h);

// Who called the dead-flag sweep C1/B223, i.e. what runs once a lifeline revive it stopped on is over:
enum { LL_CONT_BOOT = 0, LL_CONT_ITER = 1, LL_CONT_H12 = 2, LL_CONT_DISPATCH = 3 };

// ---- shared with battle_victory.c ----
extern const uint16_t kPcBlock[3];

void battleModuleTail(CtBattleHost* h, int path);

// ---- shared with battle_timing.c ----
#define CT_CRONO_CRIT_SPANEND 146 // A -> $A013 <- 0; = A+83 (the `50` popup birth) + 58 + 5.

// CT_GATO_WINDOW (rel: rear-up start -> return to idle, A3.1) is declared in battle.h: the shared length an enemy's
// action animates before it idles, also used by field.c's Hetake leap-arc render (battle_scenario2.md T1.4).
// ---- The $A013 action-freeze span (battle_loop.md sec. I; battle_span_emergence.md sec. 0.2) ----
// The `$9876`-gated loop C1/4090 runs the interpreter C1/4CA2 once a frame; span = WINDUP + POPUP (CT_FX_POPUP_LIFE) +
// TAIL (CT_ACT_TAIL_*). The windup is not ported, so the totals are pinned per `$9877` (set at dispatch: PC C1:43FF,
// GATO C1/44AF; battleActionSpan). The HP lands on the span's last frame (C1:ED1A).
#define CT_SPAN_PC_NORMAL  125  // $9877=0x00 (Crono melee, C1:4340 close) / 0x03 (Marle close melee,

                                //   battle_polish3.md sec. 3.1): the dist^2 <= 40^2 close variant.
#define CT_SPAN_PC_RANGED  137  // $9877=0x02 -> CD/5FF0[0x02]=CD/6E83: Marle's ranged crossbow (dist^2 > 40^2,

                                //   battle_polish3.md sec. 3.1; the same damage as her close 0x03, anim/span only).
#define CT_SPAN_PC_RANGED_CRIT 146 // $9877=0x0F -> CD/5FF0[0x0F]=CD/7164: Marle's crit crossbow (battle_crit.md sec. C,

                                //   battle_span_emergence.md sec. 4.5; range independent). 0x0F = CD/400E[1]; no
                                //   whole-screen flash (sec. C.3).
#define CT_SPAN_PC_CRIT    177  // $9877=0x01 -> CD/5FF0[0x01]=CD/6E4A: Crono's crit anim (battle_crit.md sec. C).

#define CT_SPAN_GATO_A     157  // $9877=0x31 (C1:44BB, $AE93==0, first turn), sec. I

#define CT_SPAN_GATO_B     224  // $9877=0x34 (C1:44E7, $AE93!=0, later turns). Note: the reconstruction is a range,

                                //   222-226 (windup 157..161, the flurry's pose/mover residual, + 58 + 7;
                                //   battle_span_emergence.md sec. 0.2 vs sec. 4.2). 224 is the midpoint, kept until
                                //   the windup emerges; the dossier does not support pinning 226.
#define CT_SPAN_GATO_SPEC  311  // $9877=0x10 (C1:469A, GATO's song / special), sec. I. Not reached in a mash fight.

#define CT_SPAN_ENEMY_AVG  202  // other enemies (no per-attack $9877 pin): the GATO spans' average (157+226+222)/3,

                                //   pinned as the copyFreeze spans are.
#define CT_SPAN_PC_TECH_CYCLONE 313 // battle_tech_slice.md sec. 3.3: Cyclone's span (windup 227 + popup 58 + tail 28,

                                //   the multi-target tail). Pinned per tech: the CD/45A6 -> CD/5EF0 -> bank-CE script's
                                //   playAnim playback is the sprite-streamer boundary (T3).
#define CT_SPAN_PC_TECH_ICE 434 // battle_tech_slice.md sec. T4: Marle's Ice span, pinned per tech like Cyclone.

#define CT_SPAN_PC_TECH_XSTRIKE 264 // sequence_table.md 9.28: X-Strike (tech $42, Crono + Frog) span in the attract's

                                //   demo battle. Pinned like the other PC techs until the bank-CE script runs its
                                //   two actors (the same boundary).
#define CT_SPAN_PC_ITEM_TONIC 166 // battle_item_slice.md sec. 5: Tonic's span (popup born at +99, HP applied at the

                                //   end). Pinned per item: the CD/5C26 config -> CD/63F0 base -> item-anim script's
                                //   playAnim playback is the sprite-streamer boundary (O3).
// battle_items_nonhp.md sec. 4: the non-HP consumables' own spans, each its own CD/5C26[sub] anim.
#define CT_SPAN_PC_ITEM_ETHER  142 // Ether  (0xC0): MP restore, span 142f

#define CT_SPAN_PC_ITEM_HEAL   125 // Heal   (0xC6): status cure, span 125f (cure at dispatch; anim still plays)

#define CT_SPAN_PC_ITEM_REVIVE 218 // Revive (0xC7): un-dead + HP 50, span 218f (HP applied at span-end)

#define ENEMY_ID_GATO      0x92 // GATO enemy id (block+0), the only enemy with a pinned per-attack $9877 table

void battleGridF110(const uint8_t* s, uint8_t* g);

// ---- shared with battle_walk.c ----
#define ROM_POSE_CLASS_TBL 0x0CFB91u /* CC/FB91: mode -> pose class (0/1/2); the tick maps class -> $86 base */

void battleUploadService(CtBattleHost* h);

// ---- shared with battle_pc.c ----
#define CT_PC_ATK_ARM         22  /* dispatch -> `02 06` run armed + `18 03` walk armed ($A15B=1)  [PREROLL+1] */

#define CT_PC_ATK_RET_STEP0   49  /* arrival -> the first `98 02 19` travel frame at +4 px/f (the op is first
                                     visited, and parks, at +47/48) */

#define CT_PC_ATK_SPANEND    102  /* arrival -> $A013 <- 0: spanEnd = popup + CT_FX_POPUP_LIFE (58) + CT_ACT_TAIL_PC (5),
                                     popup = arrival + 30 + play05(victim), play05 = the run length of the victim
                                     block's `03 05` play-once at CE/D433. 102 is the play05 = 9 case. Not ported:
                                     reading play05 from the victim's pose script (battle_animeng_script.md); other
                                     victims keep a +-4 f residual. */

                                //   Note: not the slash-1 pose at A+19; the event and the pose are on different clocks.
#define CT_CRONO_CRIT_LEAP0  23 // dispatch -> the leap's first travel frame (the windup pose onset); Crono holds

                                //   home through the pre-leap idle hold.
#define CT_CRONO_CRIT_RET_ARM  92 // A -> `98 02 19` armed (IP CE/D781)

#define CT_CRONO_CRIT_RET_GAP   2 // arm -> the first position change

#define CT_CRONO_CRIT_SNAP_HOLD 8 // R -> the `1B 19` snap

#endif
