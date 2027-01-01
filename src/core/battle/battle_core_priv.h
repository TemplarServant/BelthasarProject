// battle_core_priv.h -- what battle.c and the files cut from it share and nothing else reads.
#ifndef CT_BATTLE_CORE_PRIV_H
#define CT_BATTLE_CORE_PRIV_H
#include <stdint.h>
#include "battle_module.h"

// The icon's 4bpp tile data, mirroring CtBattlePcSheetTile's shape; vramTile is the full 0x1xx name. The ground shadow
// (CF/EA8A): one 16x16 OAM entry, name $02, attribute $A5E3 | $9F46; names $02/$03 match D1/5E82, palette 1's colours
// 13-15 are the boot's copy CC/E6D5. battle_sprite_zorder.md, "Source notes".
#define ROM_BATTLE_OBJPAL1_TAIL 0x3F9E0Au  /* FF:9E0A: OBJ palette 1 colours 13..15 (CC/E6D5 -> $213A) */
#define ENEMY_BLOCK(slot) (0x5FADu + (unsigned)(slot) * 0x80u)
// ...and a corpse's death sound the same way: CD/0043's wait CD/3E75 runs the menu pass (CD/3E78 `JSL C1/0012`), so the
// `LDA #95 / JSR CD/3B71` that follows comes after that frame's blip. audio_commands.md, "Source notes".
typedef struct CtDeathSfx { uint8_t pan; } CtDeathSfx;
// ============================================================================
// The ATB battle loop (battle_loop.md part 2 and its addenda).
//
// Combatant model (a single 11-slot index space over the two staged block arrays):
//   idx 0..2  = PC seats     block $5E2D + idx*0x80     ; alive iff party $2980+idx      != 0x80
//   idx 3..10 = enemy slots  block $5FAD + (idx-3)*0x80 ; alive iff $AF02+(idx-3)         != 0xFF
// Per-actor countdown timer $AFAB+idx (-1/tick, C1/8267); reload table $B158+idx (C1/BCEB); bar max
// $9F22+idx (the timer's last load value, battle_hud_render.md addendum 2 sec. A). PC ready queue $A6D9+,
// head $A6DD / tail $A6DE. Current actor $95D5 (0xFF = none, C1/1153); command sub-mode gates
// $95DB/$9609 (0/0 = idle, awaiting input); Att/Tech/Item cursor row $95DC.
// ============================================================================
// The pre-combat window (battle_loop.md sec. J): boot + HUD slide, then the `$993A` ramp, a static pause
// before the ATB starts counting; the combatants idle through it. battleBootIntro derives its length.
// During the intro every present timer is held equal to $9F22 at this value, so the bars draw empty
// (fill = 32 - ((timer*256/max) >> 3) is 0 whenever timer == max). The ROM's own sentinel is the 16-bit
// $AFAB = 0x011F, out of the byte timer's range; 0xFF stands in for it. battleCombatStart() overwrites the
// timers before any decrement, so the value never aliases the absent-slot 0xFF in logic.
#define CT_BATTLE_TMR_INTRO 0xFF
// Per-target damage-number origin (battle_actionfx.md P1.3/P1.6): GATO leftX 128, restY 96; Crono leftX 126, restY 129.
// centerX = leftX + 8 (the 2-digit span's centre, 8 px a digit), so the host's leftX = centerX - len(s)*8/2
// recentres any digit count.
#define CT_FX_GATO_CX  136
#define CT_FX_GATO_RY  96
#define CT_FX_CRONO_CX 134
#define CT_FX_CRONO_RY 129
// The run-off action $79 (battle_flee.md 5.2 and sec. 8): its config CD/45A6[$79] carries $987C = $86, an effect with
// no sheet and no wait (CD/0EF8 `JSR CD/0E9D / BCC ->CD/0F42`), so the pre-roll is the 13 counted frames + U = 8.
#define CT_FLEE_ACT_PREROLL   21
// ...and from its script's op 01 to `STZ $A013`: C1/40D3's #FF post on the loop-exit frame, then the five C1/007E
// waits at C1/40E1, C1/4116, C1/414B, C1/41B4 and C1/41B7.

#define CT_FLEE_FX_ARM        (CT_FLEE_ACT_PREROLL - CT_FX_LOAD_TO_FIRST_OP)
// =====================================================================================================================
// ---- The run-away end, C1/81EC-821E (disasm/notes/battle_flee.md sec. 5, 5.1, 5.2) ----
// Reached from the turn/end check when $99CD is set and $2989 bit 5 is clear; one blocking routine in the ROM (the
// turn machinery stands still until the module exits): the "Ran away!" box (CD/01B3 id 8), the run-off action $79
// (C1/895B -> C1/4058, the background program D1:6796), then the end tails FD/AAB0 and CF/FBE5 -> CD/03C9.
// =====================================================================================================================
#define ROM_FLEE_MSG_SND_TBL   ROM_MSG_SND_TBL   /* D1:EE99[id]: the results-message sound, FF = none (CD/01C3) */
#define ROM_FX_UPLOAD_VRAM     0x0D05FFu   /* CD:05FF[$CA16*2]: the tilemap quadrant's VRAM word address (CD/061A) */
// The boot's frames (disasm/notes/battle_boot_turns.md sec. 1; oracle_logical_frames.md): C1/0000 one frame after the
// field's D8, C0/1BAB's `JSL C7:0004`, the setup, C1/0038 -> CD/000C -> CD/04FD (the band's arm, the battle-start
// sound #08 the frame before the seed); then the band's 13 frames, C1/3681's 64-frame entrance loop (ended seed + 76),
// C1/8030-8127 and the main loop's first `C1/8120 INC $0027` at seed + 76 + k. Not derived: k, the CPU work of
// C1/8030-8127 (CT_BATTLE_BOOT_CPU takes the 0 of GATO and the 0AD).
#define CT_BATTLE_BOOT_CPU 0      // C1/8030-8127, frames of CPU past the entrance loop: not derived (logical 0/0/1/4)

// battle.c
extern int gTypeStepDue;
extern int gTdSkipStep;
extern int gTdExtraStep;
extern int gOpenStepF;
void battleOpenPass40A3Pass(CtBattleHost* h);
int battleDeathHold(const CtBattleHost* h);
void battleEndTeardown(CtBattleHost* h);
// battle_stage.c
void stageAll(CtBattleHost* h);
void battleCombatStart(CtBattleHost* h);
// battle_sound.c
extern CtSoundPort gBattleSnd;
extern int gBattleNmiLine, gBattleNmiPad;
void battleSndPostJsl(CtBattleHost* h, uint8_t* s);
extern int gScriptSfxN, gScriptSfxDefer;
void battleScriptSfxFlush(CtBattleHost* h);
extern CtDeathSfx gDeathSfxQ[8];
extern int gDeathSfxN;
void battleDeathSfxFlush(CtBattleHost* h);
int battleSfxPostNoPan(CtBattleHost* h, uint8_t cmd, uint8_t id);
int battleSfxPostScriptNoPan(CtBattleHost* h, uint8_t cmd, uint8_t id);
// battle_turns.c
int battleReload(const uint8_t* rom, int speed, int bs);
void battleQueueClear(uint8_t* s);
void battleEnqueue(uint8_t* s, int seat);
void battlePendingLatch8570(uint8_t* s);
void battleTurnReturn85D1(CtBattleHost* h, int seat);
void battleRemoveDead(CtBattleHost* h);
// battle_action.c
int battleWaitIsC110FA(CtBattleHost* h);
void battleMoveInit(CtBattleHost* h);
void battleDispatchScheduled(CtBattleHost* h);
void battleDispatchOpen(CtBattleHost* h);
void battleLoopSweepDue(CtBattleHost* h);
int battleThinkPending(const CtBattleHost* h);
void battleThinkTick(CtBattleHost* h);
int battleTurnTail(CtBattleHost* h, int atk, int isPc, int wasCounter, int statusFx);
void battleActClockHold(CtBattleHost* h);
void battleAdvanceAction(CtBattleHost* h);
void battleFleeOpenAction(CtBattleHost* h);
void battleStatusActOpen(CtBattleHost* h);
// battle_popups.c
int battlePopupLife(void);
void battlePopupRise(CtBattleHost* h, CtFxPopup* p, int cmb);
void battlePopupAnimator(CtBattleHost* h);
// battle_pc_pose.c
void battlePcTileUploaded(void);
void battleOpenWipe(CtBattleHost* h);
// battle_messages.c
int battleNameBoxPost(CtBattleHost* h, int id);
void battleNameBoxFrame(CtBattleHost* h);
int battleCmdMsgDue(const CtBattleHost* h, int isPc);
void battleCmdMsgBC21(CtBattleHost* h, int atk);
int battleCmdMsgTick(CtBattleHost* h, int aHeld);
// battle_death.c
void battleDeathSfxTick(CtBattleHost* h);
int battleClosePcVictim(const CtBattleHost* h);
void battleCloseDoomed41BE(uint8_t* s);
int battleH12Tail(CtBattleHost* h, int cont, int slot);
// battle_boot.c
void battleShadowStage(uint8_t* m);
void battleBootPalettes(CtBattleHost* h);
int battleBootBandArm(const CtBattleHost* h);
int battleBootResumeFrame(const CtBattleHost* h);
// battle_nmi.c
int battleIterFrameA(const CtBattleHost* h, int fxTd);
void battleNmiHead(CtBattleHost* h);
void battleNmiTail(CtBattleHost* h);
void battleFxTeardownTail(uint8_t* s);
void battleFxTeardownEnter(CtBattleHost* h);
extern int g_fxTdPassDue;
int battleFxTeardownStep(CtBattleHost* h);
void battleObjSlotPark(CtBattleHost* h);
void battleObjSlotFrame(CtBattleHost* h);
void battleOamReset(const CtBattleHost* h);
void battleOamPrioBefore(const CtBattleHost* h);
void battleOamCompose(CtBattleHost* h);
void battleOamPosesBefore(const CtBattleHost* h);
void battleOamPosesKeep(const CtBattleHost* h);
void battleOamComposeIfNone(CtBattleHost* h);
// battle_exit.c
void battleStatusClearEA9D(CtBattleHost* h);
void battleFleeProgramFrame(CtBattleHost* h);
void battleDemoEnd(CtBattleHost* h);
int battleExitFbe5Tick(CtBattleHost* h);
int battleDefeatStageTick(CtBattleHost* h);
int battleFleeStageTick(CtBattleHost* h);
#endif
