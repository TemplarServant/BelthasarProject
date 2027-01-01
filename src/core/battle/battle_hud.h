// battle_hud.h - what battle.c uses from battle_hud.c. Private to the battle module.
#ifndef CT_BATTLE_HUD_H
#define CT_BATTLE_HUD_H
#include "battle_internal.h"

// =====================================================================================================================
// The strip's WRAM images (battle_hud_upload_pipeline.md sec. 2 and 4.2, battle_hud_command_windows.md).
// The bottom strip reaches the screen as four WRAM tilemap images the menu pass writes and posts, and the next NMI DMAs:
//   $0CC0-$0E3F  BG3 rows 1..6, the command level: the names, the party rows, the command windows, the hand
//   $A6E1-$A860  BG3 rows 1..6, the Tech list (its characters from $99E3, which C1/0A88 builds from the $94D0 list)
//   $0E80-$0FFF  BG3 rows 1..6, the item list
//   $0B40-$0CBF  BG1 rows 16..21, the window frames
// The text rows go up through a one-slot record ($9EEA.., written only by CF/FD02 / FD36 / FD6A with `TDC / TAX`, gated by
// `$A0`), the frame rows through `$99E2`. The pass head C1/0C2D draws the state the previous pass left before the key
// C1/1153, so a key's effect reaches the screen a whole pass later; a seat's HP/MP/ATB is refreshed one seat a pass
// (`$A6E0`). Each routine below runs at the ROM's own step of the pass; the NMI's copy is battleStripNmiUpload
// (with the tick), and the host draws the picture from the copy.
// (DB = $7E for all of them; the direct-page scratch the ROM keeps in $80-$9B and $AD-$B7 is not mirrored -- nothing
//  reads it across the pass -- but the WRAM scratch that is ($9499, $949C-$949F, $94A0-$94CF, $A10F, $A2) is.)
// =====================================================================================================================
#define BS_W(s, a, v) ((s)[(unsigned)(a) & 0xFFFFu] = (uint8_t)(v))

#define ROM_BS_CC(a)  (0x0C0000L + (long)(a))

#define ROM_BS_D1(a)  (0x110000L + (long)(a))

extern uint8_t g_btMsg7F[0x201];

void battleFxSidesForgetAll(void);   // (battle_fx_lines.c: a mod's, the edges past the view of the shapes the last fight drew)
void battleHdmaPreset(uint8_t* s, int idx);
void battleHudBandRamps(uint8_t* s);
void battleHudChromeBase(uint8_t* s);
void battleHudBandFrame(CtBattleHost* h);
void battleIrqFrame(CtBattleHost* h);
int battleStatusScan2F97(CtBattleHost* h, int cmb);
void battleIconClear(CtBattleHost* h, int cmb);
void battleIconDispatch(CtBattleHost* h, int cmb);
void battleCloseRebase40FB(CtBattleHost* h);
void battleStatusCloseService(CtBattleHost* h);
void battleIconBuildFrame(CtBattleHost* h);
void battleFleeTrace(CtBattleHost* h, const char* ev);
unsigned battleHoldBtnMask(const CtBattleHost* h);
void battleDemoAbortFrame(CtBattleHost* h, int live);
void battleFleeCounterFrame(CtBattleHost* h, int live);
void battleRebuildReqFrame(CtBattleHost* h);
void battleFxPalRotateFrame(CtBattleHost* h);
void battlePulseFrame(CtBattleHost* h);
int battleBracketPlace(const CtBattleHost* h, const uint8_t* w, CtBattleOamEntry out[4]);
int bsRom8(long a);
int bsRom16(long a);
void bsPost(uint8_t* s, int src);
void bsRebuild(uint8_t* s);
void bsNameRows(uint8_t* s);
void bsTechBuild(uint8_t* s);
void bsItemList(uint8_t* s, uint8_t top);
void bsItemScrollRedraw(uint8_t* s, uint8_t top);
void battleMenuPassHead(CtBattleHost* h);
void battleMenuPassTail(CtBattleHost* h, const CtBattleOamEntry* b1115);
void battleMsgVwfBegin(CtBattleHost* h);
void battleMsgVwfRun(CtBattleHost* h, uint8_t quota);
void battleMsgPostTail(CtBattleHost* h, uint8_t id);
void battleMsgWindowImage(uint8_t* s);
void battleSysMsgPost(CtBattleHost* h, uint8_t id);
void battleTargetMsgPost(CtBattleHost* h, uint8_t key, uint8_t msg);
int battleTypewriterHeld(const CtBattleHost* h, int opened);
void battleOpen409C(CtBattleHost* h);

#endif
