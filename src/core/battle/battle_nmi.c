// battle_nmi.c - a fight's interrupt: the uploads, the effects' palettes and loads, the OAM as shipped, the strip.
#include "timing_rule.h"
#include "battle_ram.h"
#include "state_word.h"
#include "romview.h"
#include <stdlib.h>
#include <string.h>
#include "battle_oam_check.h"
#include "fight_list.h"
#include "objslot.h"
#include "bank7f_ram.h"
#include "menu_ram.h"     // MR_FIELD_BLOCK, for FIELD_COPY
#include "field_ram.h"
#include "field_vm.h"
#include "battle_core_priv.h"
void CtHdmaTableBuild(uint8_t* wram128);   // ct_vm.c: `JSL FD/C2C1`, the field's HDMA table builder

// CF/E510-E589, the tail every path of the upload service falls into: `LDA $A118 / BEQ / DEC $A118 / BNE`, and at 0 group
// 0's two runs go up (CC:F957 / F95F at X = 0), whatever `$A013`, `$E5` and `$A4` hold. The action's close (C1/41AF) is what
// starts it: the seats it fells lie down in their own tiles though the fight ends there and no group upload follows.
static void battleSeatTilesCountdown(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!s[BR_SEAT_TILES_UPLOAD_COUNT] || --s[BR_SEAT_TILES_UPLOAD_COUNT]) return;
  battlePcTileUploaded();
  if (g_ctBattleObjUploadHook) g_ctBattleObjUploadHook(s, 0, -1);
}
// battleUploadService -- CF/E3F8-E481, in every NMI: `LDA $A013 / BNE ->E401 / LDA $E5 / BNE ->E404`, the group upload
// (DMA channel 7 from the CC/F957 tables on $A4) and CF/E477 `INC $A4 / CMP #04 / BNE / STZ $A4`. The only net writer
// of $A4.
void battleUploadService(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  if (s[BR_ACTION_ACTIVE] || !s[BR_GROUP_UPLOAD_REQ]) {                                   // CF/E3F8-E3FF -> CF/E401 `JMP CF/E481`
    if (!h->ascOn) battleAscPmBlockService(h);                     // CF/E481 (the interpreter's tick runs it while it is on)
    battleSeatTilesCountdown(h);                                   // CF/E48A `JMP CF/E510`
    return;
  }
  if (BT_SCHEDA4(h) == 0) battlePcTileUploaded();                  // CF/E404-E473: group 0, the seats' tiles
  if (g_ctBattleObjUploadHook) g_ctBattleObjUploadHook(s, BT_SCHEDA4(h) & 3, -1);   //   (the group's two runs into VRAM)
  BT_SCHEDA4(h) = (BT_SCHEDA4(h) + 1) & 3;                               // CF/E477-E47F
  h->mem[BR_SCHED_GROUP] = (uint8_t)BT_SCHEDA4(h);                            //   (the byte; C1/10A4-10B3 borrow and restore it)
  { static int st = -1; if (st < 0) { const char* t = getenv("CT_BATTLE_SCHEDTRACE"); st = (t && *t) ? 1 : 0; }
    if (st && BT_SCHEDA4(h) == 0) fprintf(stderr, "schedwrap f%d A4=0" CT_BATTLE_NL, h->frames); }
  if (!h->ascOn) battleAscPmBlockService(h);                       // CF/E481
  battleSeatTilesCountdown(h);                                     // CF/E510
}
// Frame A of the iteration (see the header above CT_BATTLE_NAV_DELAY): C1/109D's wait has returned. Decided at the frame
// top from the clock and the holds; the walk dispatch itself runs later in the frame (battleIdleWalk on schedWalk).
// ...and never while the demo pass is in flight (h->demoPass): from the demo's turn the ROM is inside C1/8461 -> C1/B725 ->
// C1/B967, which only returns once the action has run, into the loop tail C1/83AE whose `LDA $2989 / BIT #20` ends the
// fight -- no `JMP C1/8120`, so no idle tick C1/106E and no walk dispatch C1/10A9 after the demo's action.
int battleIterFrameA(const CtBattleHost* h, int fxTd) {
  if (h->victoryHold || h->iterPh < 0 || (h->iterPh & 1) || h->mem[BR_ACTION_ACTIVE] || fxTd || battleDeathHold(h) || h->demoDispatchAt >= 0 ||
      h->demoPass || h->stActOpenAt >= 0 || h->llSeat >= 0) return 0;
  for (int slot = 0; slot < 8; slot++) if (h->enThinkDelay[slot] > 0) return 0;   // a turn inside C1/4058
  // ...a PC's too: C1/4058 (`INC $A0FD / JSL CC/F06B`) and its two waits C1/405F / C1/40A0 are the action state, which never
  // reaches the idle tick's dispatch C1/10A9 -- the enemies' published poses hold from there.
  if (h->pcThinkDelay > 0) return 0;
  for (int slot = 0; slot < 8; slot++) if (h->enMsgHold[slot] > 0) return 0;      // ...or inside its message's CD/0295
  // ...or the handler is still in its counter loop C1/8671-881C (a victim's block 2 decoding, its name box CD/0295, its
  // turn's C1/4058): the loop C1/8120 has not come round, so there is no C1/106E and no dispatch C1/10A9.
  // battle_loop.md.
  if (battleCounterPhase(h)) return 0;
  return 1;
}
// $96F8,X -- the slot's present flag itself, as C1/3349 / CC/ECC0 read it: staged by CC/EC23 `INC $96F8,X` (the boot),
// cleared by CF/FE7B `STZ $96F5,X` when a corpse's death routine ends (docs/SHADOW_PROPOSAL.md, S4).
int battleSlotStaged(const uint8_t* s, int slot) {
  return s[BR_PRESENT + 3 + slot] != 0;
}
// CD/11E4: one 64-tile 2bpp sheet built into $7E:2D00..$30FF (16 bytes a tile), from the 64 words at CF:8000 + X*64.
// Each word w names a pool tile at CF:0000 + ((w & 1FFF) << 3) (CD/12B8 copies its 8 words); bits 15-14 pick the
// handler through CD:1219: 00 copy, 01 H-flip (CD/127A: each byte through C0:FD00, the bit-reversal table), 10 V-flip
// (CD/1229: words 0<->E 2<->C 4<->A 6<->8), 11 V-flip then H-flip (CD/1221). The direct-page bookkeeping ($53-$55,
// $61, $67-$6A) is the loop's own scratch and CD/0FD0 rewrites $53 before anything reads it; not kept.
void battleFxSheetBuild(CtBattleHost* h, int X) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  #define FXW(a) ((long)((a) + 1) < rl ? (CtRomByte(rom, 0x400000L, (long)((a))) | (CtRomByte(rom, 0x400000L, (long)((a) + 1)) << 8)) : 0)
  int ptr = (((X & 0xFFFF) << 6) + 0x8000) & 0xFFFF;               // CD/11E8-11F5
  int y = 0;                                                       // CD/11F7
  for (int n = 0; n < 0x40; n++, ptr = (ptr + 2) & 0xFFFF) {       // CD/11F9 $67 = 40 .. CD/1213
    long wa = ROM_BANK_CF + ptr;                                     // CF:$53
    int w = FXW(wa);                                               // CD/11FE LDA [$53]
    int kind = (w >> 14) & 3;                                      // CD/1200-1206 XBA / LSR x5 / AND #0006
    int y0 = y;
    long src = 0x0F0000L + (((w & 0x1FFF) << 3) & 0xFFFF);          // CD/12B8-12C0: CF:0000 + X
    for (int k = 0; k < 16; k++) if (0x2D00 + y0 + k < 0x10000 && src + k < rl) s[FR_BATTLE_OBJ_SHEET_MIRROR + y0 + k] = CtRomByte(rom, 0x400000L, (long)(src + k));
    if (kind >= 2)                                                 // CD/1229 (and CD/1221 through it): V-flip
      for (int i = 0; i < 4; i++) {
        int lo = 0x2D00 + y0 + 2 * i, hi = 0x2D0E + y0 - 2 * i;
        uint8_t t0 = s[lo], t1 = s[lo + 1];
        s[lo] = s[hi]; s[lo + 1] = s[hi + 1]; s[hi] = t0; s[hi + 1] = t1;
      }
    if (kind & 1)                                                  // CD/127A (CD/1275, CD/1221): H-flip
      for (int k = 0; k < 16; k++) s[FR_BATTLE_OBJ_SHEET_MIRROR + y0 + k] = CtRomByte(rom, 0x400000L, (long)(ROM_BIT_REVERSE + s[FR_BATTLE_OBJ_SHEET_MIRROR + y0 + k]));
    y = y0 + 16;
  }
  #undef FXW
}
#undef FXPB
// CD/0607 (from CD/08A4 while the HUD band is still, `$CA1E == 0`): a program's block request ($CA17, source $CA18) goes
// up as 16 rows of 16 words to CD:05FF[$CA16*2] (+0x20 words per row) through D1/E8D9's DMA, unless it is the same
// quadrant ($CD1F) and the same source ($CD20) as the last upload. `INC $A01F` after one.
static void battleFxTilemapUpload(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || !s[BR_FX_BLOCK_UPLOAD_REQ]) return;                                  // CD/0607
  s[BR_FX_BLOCK_UPLOAD_REQ] = 0;                                                   // CD/060C
  int a = (s[BR_FX_BLOCK_UPLOAD_QUADRANT] * 2) & 0xFF; s[BR_FX_BLOCK_UPLOAD_QUADRANT] = 0;                   // CD/060F-0614
  int va = CtRomByte(rom, 0x400000L, (long)(ROM_FX_UPLOAD_VRAM + a)) | (CtRomByte(rom, 0x400000L, (long)(ROM_FX_UPLOAD_VRAM + a + 1)) << 8);   // CD/061A
  int src = s[BR_FX_BLOCK_UPLOAD_SRC] | (s[BR_FX_BLOCK_UPLOAD_SRC + 1] << 8);
  if (a == s[BR_FX_BLOCK_LAST_QUADRANT]) {                                            // CD/0624
    if (src == (s[BR_FX_BLOCK_LAST_SRC] | (s[BR_FX_BLOCK_LAST_SRC + 1] << 8))) {                   // CD/062C BEQ -> skip
      if (battleFleeProgTraceOn()) fprintf(stderr, "fxupload f%d same block %04X: none\n", h->frames, src);
      return; }
  } else s[BR_FX_BLOCK_LAST_QUADRANT] = (uint8_t)a;                                   // CD/0636
  s[BR_FX_BLOCK_LAST_SRC] = (uint8_t)src; s[BR_FX_BLOCK_LAST_SRC + 1] = (uint8_t)(src >> 8);       // CD/0631 / CD/063C
  for (int r = 0; r < 16; r++) {                                   // D1/E8D9: 16 transfers of 0x20 bytes
    long vb = ((long)va + r * 0x20) * 2 - 0xF800;
    for (int i = 0; i < 0x20; i++) {
      long from = (long)src + r * 0x20 + i;
      if (vb + i >= 0 && vb + i < (long)sizeof h->fxBg3Map && from < 0x10000) h->fxBg3Map[vb + i] = s[from];
    }
  }
  s[BR_FX_BLOCK_UPLOADS]++;                                                     // CD/0648
  if (battleFleeProgTraceOn()) fprintf(stderr, "fxupload f%d vram=%04X src=%04X\n", h->frames, va, src);
}
static void battleOamUpload(const CtBattleHost* h);
static void battleOamBuildCheck(const CtBattleHost* h);
// CD/064B-06AF, where CD/0607 ends on every NMI it runs: `LDX #0200 / STX $45 / INC $CE14`, then ONE HALF of the
// message window's text tiles, picked by the count's bit 0 -- the window up (`$CCEC` = 10): $200 bytes of the strip,
// $7E:B400 -> VRAM $5800 (odd) or $7E:B600 -> $5980 (even), through CD/3E8E; the window down (CD/065A-0693): CD:06B2's
// zero word to the same half. `$CE14` is never initialised. battle_message_window.md.
static void battleMsgStripUpload(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[BR_MSG_STRIP_HALF_PARITY]++;                                                     // CD/0650
  int odd = s[BR_MSG_STRIP_HALF_PARITY] & 1;
  uint8_t* v = h->msgStripVram + (odd ? 0 : 0x200);
  if (s[BR_MSG_WINDOW_PRESET] == 0x10) memcpy(v, s + BR_MSG_STRIP + (odd ? 0 : 0x200), 0x200);   // CD/0694-06AF
  else memset(v, 0, 0x200);                                        // CD/065A-0693
  h->msgStripLive = 1;
}
// The battle NMI's part the effect layer needs, in its order (D1/E780 -> CD/0C95 -> CD/088D): D1/E7AF's staging commit
// ($BE8D/$BE8F := $BE89/$BE8B, $BE95/$BE97 := $BE91/$BE93), CD/08A4 (CD/0607 while $CA1E == 0), CD/08B8 ($2123 $2124
// $2125 $212A $212B := $C861..$C865, $BE93 := $C866, $C151/$C153 := $C155/$C157) and CD/08F1 (CD/0AEE: channel 7 reads
// $C9CF when $7C is odd, $C9A2 when even). The runner, the lock and the objslots follow in the same NMI, then
// D1/E7DE's `$7C++`. battle_effect_orbit.md.
void battleNmiHead(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[BR_PPU_HDMA_TM] = s[BR_PPU_STAGE_TM]; s[BR_PPU_HDMA_TM + 1] = s[BR_PPU_STAGE_TM + 1]; s[BR_PPU_HDMA_TM + 2] = s[BR_PPU_STAGE_TM + 2]; s[BR_PPU_HDMA_TM + 3] = s[BR_PPU_STAGE_TM + 3];   // D1/E7AF-E7B8
  s[BR_PPU_HDMA_CGWSEL] = s[BR_PPU_STAGE_CGWSEL]; s[BR_PPU_HDMA_CGWSEL + 1] = s[BR_PPU_STAGE_CGWSEL + 1]; s[BR_PPU_HDMA_CGWSEL + 2] = s[BR_PPU_STAGE_CGWSEL + 2]; s[BR_PPU_HDMA_CGWSEL + 3] = s[BR_PPU_STAGE_CGWSEL + 3];   // D1/E7BB-E7C4
  if (getenv("CT_FXHEADDBG")) fprintf(stderr, "fxhead f%d CA17=%02X CA1E=%02X CA18=%02X%02X CD1F=%02X CD20=%02X%02X\n", h->frames, s[BR_FX_BLOCK_UPLOAD_REQ], s[BR_HUD_BAND_MODE], s[BR_FX_BLOCK_UPLOAD_SRC + 1], s[BR_FX_BLOCK_UPLOAD_SRC], s[BR_FX_BLOCK_LAST_QUADRANT], s[BR_FX_BLOCK_LAST_SRC + 1], s[BR_FX_BLOCK_LAST_SRC]);
  if (s[BR_HUD_BAND_MODE] == 0) battleFxTilemapUpload(h);                    // CD/08A4
  else if (s[BR_FX_BLOCK_UPLOAD_REQ] && battleFleeProgTraceOn()) fprintf(stderr, "fxupload f%d held: $CA1E=%02X\n", h->frames, s[BR_HUD_BAND_MODE]);
  // CD/0607's tail, the message window's text tiles: CD/088D is the service of `$7E` = 1 / 2 (D1/E7DA `JSL CD/0C95`'s
  // table CD:0C83 = 09F1, 088D, 088D) -- the boot's D1/F24B `STZ $7E` keeps CD/09F1 there until C1/0034's CD/0399, the
  // band's arm in the port's frames (battleStripNmiUpload) -- and its `LDA $7ECE0F / BEQ`, `LDA $CA1E / BNE` lead to it.
  if (h->frames >= battleBootBandArm(h) && s[BR_HUD_BAND_MODE] == 0 && !s[BR_VRAM_POST_WIDE]) battleMsgStripUpload(h);
  for (int k = 0; k < 5; k++) h->fxWinSel[k] = s[BR_WINDOW_REG_STAGE + k];      // CD/08B8-08D7
  s[BR_PPU_STAGE_CGWSEL + 2] = s[BR_COLDATA_REQ];                                           // CD/08DB
  s[BR_WINDOW_TOP] = s[BR_WINDOW_TOP_STAGE]; s[BR_WINDOW_TOP + 1] = s[BR_WINDOW_TOP_STAGE + 1]; s[BR_WINDOW_TOP + 2] = s[BR_WINDOW_TOP_STAGE + 2]; s[BR_WINDOW_TOP + 3] = s[BR_WINDOW_TOP_STAGE + 3];   // CD/08E1-08EA
  h->fxWinTbl = (s[BR_NMI_FRAME_COUNT] & 1) ? BR_HDMA_WINDOW_TABLE_ODD : BR_HDMA_WINDOW_TABLE_EVEN;                   // CD/0AEE
  memcpy(h->fxCgram, s + BR_CGRAM_LIVE, sizeof h->fxCgram);             // CD/08B4 JSL C1/0009 -> CF/E3C0: the whole live page to CGRAM
  // (The afterimage's trailShown is published by its compose step, battle_script_anim.c battleTrailCompose.)
  // The OAM DMA ships $7E:0700/0900 as the frame left them. The compose (CF/E8AF, vPos 13) rewrites entry 4 on with the
  // combatants every frame, so entries 4-19 hold a program's sprite cloud only when CD/2BFC ran after it (vPos 155).
  memcpy(h->fxOamCloud, s + BR_FX_CLOUD_OAM_X, sizeof h->fxOamCloud);
  memcpy(h->objPalShown, h->objPalCmp, sizeof h->objPalShown);    // the combatants' attributes the compose wrote
  h->shadowAttrShown = h->shadowAttrCmp;                          // ...and the shadows'
  battleOamUpload(h);                                             // ...and the mirror they are in: CF/E300-E330
  battleOamBuildCheck(h);                                         // the ROM's mirror from that state: the sprites' OAM
  memcpy(h->dissolveStepShown, h->dissolveStep, sizeof h->dissolveStepShown);   // CD/3ED2's tiles: the corpse's dither level
  memcpy(h->dissolvePktShown, h->dissolvePkt, sizeof h->dissolvePktShown);      // ...and the next level's packets shipped
  for (int k = 0; k < 8 && g_ctBattleObjUploadHook; k++)          // ...into the VRAM image: group -5, the corpse's tiles
    if (h->dissolveActive[k] && h->dissolveStepShown[k] >= 0)     //   with every level's ANDs its packets shipped
      g_ctBattleObjUploadHook(h->mem, -5, (3 + k) | (h->dissolveStepShown[k] << 8) | (h->dissolvePktShown[k] << 16));
  if (h->dissolveRunning >= 0 && getenv("CT_BATTLE_DISSOLVETRACE"))            // the level and packets on the next picture
    fprintf(stderr, "dissolveshown f%d slot%d step=%d pkt=%d of %d type=%d\n", h->frames, h->dissolveRunning,
            h->dissolveStepShown[h->dissolveRunning], h->dissolvePktShown[h->dissolveRunning],
            battleDissolvePackets(h, h->dissolveRunning), h->mem[BR_CELL_LAYOUT + 3 + h->dissolveRunning] & 7);
  memcpy(h->fxObjShown, h->fxObjCmp, sizeof h->fxObjShown);       // ...and the effect objects' cells
  memcpy(h->fxObjMatShown, h->fxObjMatCmp, sizeof h->fxObjMatShown);
  h->fxObjGateShown = h->fxObjGateCmp;
  memcpy(h->fxOamCloudHi, s + BR_FX_CLOUD_OAM_HIGH, sizeof h->fxOamCloudHi);
  h->fxOamCloudOn = h->fxCloudRan; h->fxCloudRan = 0;
  memcpy(h->brkOamShown, h->brkOam, sizeof h->brkOamShown);       // entries 0-3 as the main loop last wrote them
  h->brkOnShown = h->brkOn;
  memcpy(h->handOamShown, h->handOam, sizeof h->handOamShown);   // ...or the target hand's, the same entries
  h->handVisShown = h->handVis;
  h->handPageShown = h->handPage;
                                                                   //   (written at vPos 235, before this NMI's FD/E39C fades it)
}
// C0/2C41: the field's layer scroll, still running under the battle (disasm/notes/battle_boot.md, "C0/2C41 is the
// field's layer scroll"): D1/E7E3 `JSL CD/0C89` -> `BRL C0/2C41` on C0/0918's copy of the field's $0920-$1DFF at
// $7F:2000; $7F:3415 bit 1 = BG2 drifts, bit 2 = BG3, each axis a 4.4 speed onto the 16-bit position and the battle's
// scroll word $2C74/$2C76 (BG2) or $2C78/$2C7A (BG3). Only BG2's X has the `BEQ` that skips a zero fraction (2C70).
#define DRIFT_SPEED(bg, axis) FIELD_COPY(FV_LAYER_OWN_SPEED + 2 * ((bg) - 1) + (axis))      // bg 1 = BG2, 2 = BG3; axis 0 = X, 1 = Y
#define DRIFT_FRAC(bg, axis)  FIELD_COPY(FR_SCROLL_FRAC + 2 * (bg) + (axis))
static void battleFieldScrollAxis(uint8_t* s, int bg, int axis) {
  const int acc = DRIFT_FRAC(bg, axis), word = 4 * bg + 2 * axis, pos = FIELD_COPY(BR_FIELD_SCROLL_COUNTERS + word), out = BR_BATTLE_SCROLL + word;
  uint8_t a = s[acc];
  int p = s[pos] | (s[pos + 1] << 8);
  if (!(a & 0x80)) p = (p + (a >> 4)) & 0xFFFF;                              // 2C74 LSR x4 / ADC
  else p = (p - ((uint8_t)((a ^ 0xFF) + 1) >> 4)) & 0xFFFF;                  // 2C8C EOR #FF / INC / LSR x4 / SBC
  s[pos] = (uint8_t)p; s[pos + 1] = (uint8_t)(p >> 8);                       // 2C81 / 2C9F
  s[out] = (uint8_t)p; s[out + 1] = (uint8_t)(p >> 8);                       // 2C84 / 2CA2 STA $7E2C74
  s[acc] = !(a & 0x0F) ? 0 : (a & 0x80) ? (uint8_t)(a | 0xF0) : (uint8_t)(a & 0x0F);   // 2CA8-2CBA
}
static void battleFieldScrollTick(uint8_t* s) {
  if (s[FIELD_COPY(FR_LAYER_MAP_BUILT)] & 0x02) {                                      // 2C4F LDA $3415 / BIT #02
    s[DRIFT_FRAC(1, 0)] = (uint8_t)(s[DRIFT_SPEED(1, 0)] + s[DRIFT_FRAC(1, 0)]);       // 2C59-2C60
    s[DRIFT_FRAC(1, 1)] = (uint8_t)(s[DRIFT_SPEED(1, 1)] + s[DRIFT_FRAC(1, 1)]);       // 2C63-2C6A
    if (s[DRIFT_FRAC(1, 0)]) battleFieldScrollAxis(s, 1, 0);                           // 2C6D LDA / BEQ ->2CBD
    battleFieldScrollAxis(s, 1, 1);                                                    // 2CBD
  }
  if (s[FIELD_COPY(FR_LAYER_MAP_BUILT)] & 0x04) {                                      // 2D0B LDA $3415 / BIT #04
    s[DRIFT_FRAC(2, 0)] = (uint8_t)(s[DRIFT_SPEED(2, 0)] + s[DRIFT_FRAC(2, 0)]);       // 2D15-2D1C
    s[DRIFT_FRAC(2, 1)] = (uint8_t)(s[DRIFT_SPEED(2, 1)] + s[DRIFT_FRAC(2, 1)]);       // 2D1F-2D26
    battleFieldScrollAxis(s, 2, 0);                                                    // 2D29
    battleFieldScrollAxis(s, 2, 1);                                                    // 2D77
  }
}
#undef DRIFT_SPEED
#undef DRIFT_FRAC
// The two frames before the fight's NMI (disasm/notes/battle_boot.md, "The fight's NMI starts on the third tick"):
// tick 1 is the field's C0/1895-18A4 (the drift, FD/C2C1, FD/E39C under the field's NMI), tick 2 is C1/0000's first
// frame (D1/F1B0 installs the fight's NMI and IRQ, zeroes $7C, drifts once; the NMI is still the field's). D1/E77C runs
// only from tick 3.
int battleFightNmiOn(const CtBattleHost* h) { return h->frames >= 3; }
void CtMenuClockTick(uint8_t* mem);   // player.c: C2/85AE, the play clock
void battleNmiTail(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!battleFightNmiOn(h)) {
    battleFieldScrollTick(s);                                      // C0/1895 JSL C0/2C41 (tick 1), D1/F1D7 (tick 2)
    if (h->frames == 1) {
      // C0/1899 `LDA #80 / TSB $53`, C0/189D JSR C0/00DE -> FD/C2C1, C0/18A0 `LDA #80 / TRB $53`: the build of the fight's
      // entry runs with $53 bit 7 set, so mode 0 ends in the battle tail (FD/C401 / C95D) and NOT in FD/C5E2 / C732 -- the
      // wave's phase $1DFB does not step. battle_boot.md.
      s[FR_HDMA_BUILD_FLAGS] |= 0x80; CtHdmaTableBuild(s); s[FR_HDMA_BUILD_FLAGS] &= 0x7F;
      // C0/18A4 JSR C0/EC60, the field's last wait before C0/18A7's `JSL C1:0000`: its head counts the idle counter
      // (`LDA $0158 / INC A / AND #83FF`). MEASURED on the rule's cartridge, playthrough leg 125: $0158 5C -> 5D at f324
      // (C0:EC6C) on the fight's entry; the port skipped it and every idle roll after the fight landed 2 frames late.
      int c = ((s[BR_FIELD_IDLE_COUNTER] | (s[BR_FIELD_IDLE_COUNTER + 1] << 8)) + 1) & 0x83FF;
      s[BR_FIELD_IDLE_COUNTER] = (uint8_t)c; s[BR_FIELD_IDLE_COUNTER + 1] = (uint8_t)(c >> 8);
    }
    // ...and both NMIs are the field's C0/EA63, which reaches C0/EC15 `JSL C2/8002` whatever $0152 says: the pad latch
    // and in it C2/85AE, the play clock (C0/0C70 seeds the $01F8 cursor from it;
    // disasm/notes/field_f8_cursor_play_clock.md).
    CtMenuClockTick(s);                                            // C0/EC15 `JSL C2/8002` -> C2/85AE
    return;
  }
  // D1/E7DA `JSL CD/0C95` = `LDA $7E / ASL / TAX / JSR ($0C83,X)`: with $7E = 1 or 2 that is CD/088D, the service that
  // ends in `JSL C2/8002` (the pad latch and the play clock). $7E is 0 (CD/09F1, no latch) until the boot's C1/0034
  // `JSL CD/0003` (CD/0399 `LDA #01 / STA $7E`), which lands the frame before the band's seed (CD:0512).
  if (h->frames >= battleBootBandArm(h)) CtMenuClockTick(s);
  if (s[BR_PAUSED]) return;                                           // D1/E7DE
  battleFieldScrollTick(s);                                        // D1/E7E3 JSL CD/0C89 -> C0/0002 -> C0/2C41
  CtLe16* count = (CtLe16*)(s + BR_NMI_FRAME_COUNT); ct16Set(count, ct16(count) + 1);               // D1/E7E7 `LDX $7C / INX / STX $7C`
}
// A frame of the module's exit tail (disasm/notes/battle_boot.md, "The exit tail's NMI (D1/F4C0)"): CD/043E
// `JSL C0/000B` and CD/0444 run inside the battle, so its main loop sits in the SPC handshake while its NMI keeps
// coming. That NMI is D1/F4C0, not the fight's: the CGRAM page, C0/0005 -> C0/0AFF (the field's HDMA tables), the
// scrolls, `JSL CD/0C89` -> C0/2C41 with no $CD02 gate, and FD/E39C, the objslot records; no `$7C++`.
void CtBattleTailFrame(CtBattleHost* h, int db0) {
  if (!h) return;
  // D1/F4C0-F4DC: `STA $00420C` (long), `LDA $4210`, $4200 = A1, `STZ $47`, then D1/F4DE `JSL CD/09CE` -- and nothing of
  // the fight's NMI service. CD/09CE's stores are absolute and D1/F4C0 never sets DB, so they reach the PPU only when
  // the interrupted code runs with DB = 0 (inside C7, `db0`); under CD/0428-0436's fade poll and CD/044A's wait DB is
  // $7E and they land in WRAM. battle_exit_fade_poll.md.
  if (db0) memcpy(h->fxCgram, h->mem + BR_CGRAM_LIVE, sizeof h->fxCgram);   // the page $7E:2200 x 0200 to CGRAM 00
  else {
    static const uint8_t ch7[8] = { 0x02, 0x22, 0x00, 0x22, 0x7E, 0x00, 0x02, 0x00 };   // CD/09CE's channel-7 setup
    h->mem[0x2121] = 0x00; memcpy(h->mem + 0x4370, ch7, 8); h->mem[0x420B] = 0x80;
  }
  // D1/F4E2 JSL C0/0005 -> C0/0AFF: `LDA #80 / TSB $53`, FD/C2C1 twice (both table sets built; $0153 bit 0 back where
  // it was), `TRB $53`, FD/C1EE: the field's tables are live again under the tail, and its STA $420C (absolute: the
  // interrupted code's bank) decides whether they run (CtAudioSetRuleHdma, the exit's chain).
  h->mem[FR_HDMA_BUILD_FLAGS] |= 0x80; CtHdmaTableBuild(h->mem); CtHdmaTableBuild(h->mem); h->mem[FR_HDMA_BUILD_FLAGS] &= 0x7F;
  // ...and so does the picture (battle_fx_lines.c CtBattleLinesFill): with DB = 0 the field's channels feed its registers, over the
  // fight's CGWSEL and window selects, which no channel of the field's writes; with DB = $7E (CD/0428-0436's poll, before
  // the song) HDMA is off (D1/F4CE) and they all hold. battle_boot.md, "The tail's picture".
  gBattleTailHdma = db0 ? 1 : 2;
  // D1/F4F5-F545: the six scroll registers take `$2C70..$2C7B` themselves -- no records any more -- with long stores,
  // BEFORE D1/F549's drift: the picture shows the counters as the last NMI left them (CtBattleArenaFillWords: these
  // words). battle_picture_lags.md.
  memcpy(gArenaFillWords, h->mem + BR_BATTLE_SCROLL, sizeof gArenaFillWords); gArenaFillMem = h->mem;
  battleFieldScrollTick(h->mem);                                   // D1/F549 JSL CD/0C89 -> C0/0002 -> C0/2C41
  battleObjSlotFrame(h);                                           // D1/F54D JSL FD/FFF7 -> FD/E39C
}
// The effect teardown the main loop runs (C1/10A0 / C1/10BD `JSL CD/0009` -> CD/04AA): CD/04B5-04C4 sends it into
// CD/0453 when `$CE11 == 0`, `$CCEA != 0` and `$A013 == 0`. CD/0453 waits frames itself, so the main loop does not
// iterate while it runs: t 0..3 the four VRAM packets (CD/0453-0460), t 4 CD/0463-048C, t 5 CD/048F's CD/0CF6, fifteen
// frames, t 20 the tail CD/0497-04A2 (the short path: t 4 -> t 5). The frame table: battle_effect_orbit.md.
static void battleFxPalRestore(uint8_t* s) {                      // CD/0E23: colours 24-31 back from $CCEE
  for (int x = 0; x < 0x10; x++) { s[BR_CGRAM_BASE + 48 + x] = s[BR_CGRAM_24_31_SAVED + x]; s[BR_CGRAM_LIVE + 48 + x] = s[BR_CGRAM_24_31_SAVED + x]; }
}
// CD/0E61 and CD/0E79, one body: CD/0E35 (CD/0E23's restore; `$55` = `$2C6B` bit 6; `$53` = CE:EFFA[$55]; X = $55 * 16,
// + $20 with `$2A21` bit 0), `$55` set -> RTS, else eight bytes from the table + X into `$CCDA`, `$CCD9` = `$53` and
// `$CCE5` bit 7; the NMI's CD/0C4F copies the record to `$0598` the frame after. The two tables differ only in their
// last pair: CD/0E79's CE:EFFE fades CGRAM $10-$1F down (the effect load's, CD/0F04 / CD/0F20), CD/0E61's CE:F006 fades
// them back up (CD/0453's).
#define ROM_FX_PALREC_MODE     0x0EEFFAu   /* CE:EFFA  50 50 50 50 */
#define ROM_FX_PALREC_LOAD     0x0EEFFEu   /* CE:EFFE  the load's fade-down (CD/0E81) */
#define ROM_FX_PALREC_TEARDOWN 0x0EF006u   /* CE:F006  the teardown's fade-up (CD/0E69) */
static void battleFxPalRecordArm(uint8_t* s, unsigned table) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  battleFxPalRestore(s);                                           // CD/0E35 JSR CD/0E23
  int f55 = (s[BR_FIELD_CGWSEL + 1] & 0x40) ? 1 : 0;                            // CD/0E38-0E43
  if (!rom || f55 || (long)table + 0x28 >= rl) return;             // CD/0E64-0E66 / CD/0E7C-0E80: `$55` set -> RTS
  int x = (s[BR_BATTLE_FLAGS_3] & 1) ? 0x20 : 0;                              // CD/0E4C-0E5D (X = $55 * 16, + 20 with $2A21 bit 0)
  for (int y = 0; y < 8; y++) s[BR_PAL_STAGE_C_REC + 1 + y] = CtRomByte(rom, 0x400000L, (long)(table + x + y));  // CD/0E69-0E75 / CD/0E81-0E8D
  s[BR_PAL_STAGE_C_REC] = CtRomByte(rom, 0x400000L, (long)(ROM_FX_PALREC_MODE));                             // CD/0E46-0E4A + CD/0E8F-0E91 ($53 = CE:EFFA[$55])
  s[BR_PAL_RECORD_COMMIT] |= 0x80;                                               // CD/0E94-0E99
}
void battleFxLoadPalArm(uint8_t* s) { battleFxPalRecordArm(s, ROM_FX_PALREC_LOAD); }   // CD/0E79
void battleFxTeardownTail(uint8_t* s) {
  s[BR_FX_PROGRAM_ID] = 0; s[BR_FX_PROGRAM_ID + 1] = 0; s[BR_FX_PROGRAM_ENDED] = 0;                      // CD/0497-049C (X 16-bit: STX writes both bytes)
  battleFxPalRestore(s);                                           // CD/049F JSR CD/0E23
}
int battleFxTeardownDue(const CtBattleHost* h) {          // CD/0009 -> CD/04AA would enter CD/0453 now
  const uint8_t* s = h->mem;
  if (s[BR_SHEET_UPLOAD_BUSY] || !s[BR_FX_PROGRAM_ENDED] || s[BR_ACTION_ACTIVE]) return 0;            // CD/04B5-04C2
  // CD/0009 is reached from the next iteration's idle state (C1/8121 INC $0027, C1/8127 JSR C1/0003 -> C1/107E wait ->
  // C1/10A0), i.e. only when the combat goes on. An action that ends the battle leaves through the end path instead,
  // whose own CD/0453 is CD/03B4's (the port's exitCd0c).
  // Not ported: C1/356D, the victory stager, also opens with `JSL CD0009`; a victory whose last action ran a program
  // would run the teardown there (none of the measured fights ends on such an action).
  if (h->victoryHold || h->fleeStage || h->exitDemo) return 0;
  if (h->demoPass) return 0;                                       // C1/83AE `LDA $2989 / BIT #20 / BNE ->83B8`: the demo's
                                                                   //   pass ends the battle instead of `JMP C1/8120` (G0)
  // Nor while the action's handler tail runs the counters (C1/8671-881C): the main loop does not iterate until C1/881C.
  // A counter's own window reaches CD/0009 itself (C1/4058's C1/40A3 `JSR C1/10FA` -> C1/1110 `JSL CD0009`, before
  // C1/40A6 `INC $A013`): battleFxTeardownAtOpen.
  if (battleCounterPhase(h)) return 0;                             // (the handler's tail: no main loop)
  return 1;
}
void battleFxTeardownEnter(CtBattleHost* h) {              // CD/04C4 JSR CD/0453
  uint8_t* s = h->mem;
  h->fxTeardownT = 1; h->fxTeardownLong = 1; h->fxTeardownRuns++;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-fx-teardown f%d enter CCA2=%02X 99D2=%02X CD07=%02X\n",
                                         h->frames, s[BR_FX_PROGRAM_ID], s[BR_ARENA_KIND], s[BR_FX_TEARDOWN_SHORT]);
}
int battleFxTeardown(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // CD/03B4's own CD/0453 (the exit, h->exitCd0c) is stepped by the exit machine (battleFleeStageTick), once a frame;
  // this is the main loop's CD/0009 (and CD/0043's and CD/0E05's own `JSL CD04AA`, which reach the same CD/04AA).
  // Stepping it here as well would run the exit's teardown two steps a frame.
  // Nor inside CF/FBE5's waits (h->fbe5St): the module's exit is a blocking chain the main loop never leaves for its
  // CD/0009, so an effect's sheets wait for CD/03B4's own CD/0453 (`LDA $CD0C / BEQ`).
  if (h->exitCd0c || h->fbe5St || gLastEnd.on == 1) return 0;     // (...nor CD/0DD8's own `JSL CD04AA`: battleExitLastForm)
  if (!h->fxTeardownT) {
    if (!battleFxTeardownDue(h)) return 0;
    // (No end-of-fight skip: the main loop's C1/8120 runs C1/0003 #03, the idle tick and its CD/0009, before C1/8130's
    //  checks, C1/B223 -> C1/813F (defeat) and C1/8167 (victory).)
    battleFxTeardownEnter(h);
    gTdSkipStep = 1;                                               // (the step around the teardown: gTdSkipStep, above)
  }
  if (!battleFxTeardownStep(h)) gTdExtraStep = 2;
  return 1;
}
// A counter's window, C1/4058: its two C1/007E waits, then C1/40A3 `JSR C1/10FA` reaches C1/1110 `JSL CD0009` before
// C1/40A6 `INC $A013`, so an effect program the provoking action left loaded (`$CCEA` set, CD/04B5-04C2) is torn down
// here, inside the open. Returns 1 when the teardown was entered (the open waits for it). battle_counter_gating.md.
int battleFxTeardownAtOpen(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  if (h->fxTeardownT || h->exitCd0c || h->fbe5St) return 0;
  if (s[BR_SHEET_UPLOAD_BUSY] || !s[BR_FX_PROGRAM_ENDED] || s[BR_ACTION_ACTIVE]) return 0;            // CD/04B5-04C2
  battleFxTeardownEnter(h);
  battleFxTeardownStep(h);                                         // its first frame is the open's
  return 1;
}
int g_fxTdPassDue;                                          // the main loop's CD/0453 frame owes its CD/3E75 pass
int battleFxTeardownStep(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int t = h->fxTeardownT++ - 1;
  // Every frame of CD/0453 after its first ends in CD/3E75: `JSR CD/3E7D` (the NMI) then `JSL C1/0012` = C1/10E3, the
  // menu pass when the frame service raised `$993A` -- AFTER that frame's NMI, as in every other blocking chain. The
  // main loop's CD/0009 is stepped at the head of the tick, ahead of its frame service (g_fxTeardownPreNmi), so its pass
  // is owed (g_fxTdPassDue) and made in battleTickBody's `fxTd` branch; the exit's own CD/0453 is stepped past the
  // service already. battle_picture_lags.md.
  if (t >= 1) {
    if (g_fxTeardownPreNmi) g_fxTdPassDue = 1;
    else if (s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }
  }
  // CD/0460's CD/3ED2 ships the $0F80 bytes in $400 packets, four frames -- or in one of $1000 when `$CE0F` is set
  // (CD/3EF8; program op 80 17's `INC $CE0F`): P = its frames.
  static int P = 4;
  if (t <= 0) P = s[BR_VRAM_POST_WIDE] ? 1 : 4;
  if (t == P) {
    s[BR_FX_SHEETS_LOADED] = 0; s[BR_SCROLL_REFILL_MODE] = 0;                                   // CD/0463-0466
    if ((s[BR_ARENA_KIND] & 0x80) || s[BR_FX_TEARDOWN_SHORT]) h->fxTeardownLong = 0;    // CD/0469-0471 -> CD/0497
    else {
      int a = s[BR_FX_PROGRAM_ID];                                           // CD/0E9D
      int sec = !(a == 0x86 || (a >= 0x7B && a <= 0x7F));
      if (sec && ((s[BR_BATTLE_FLAGS_3] & 1) || ((s[BR_FIELD_TM] | s[BR_FIELD_TM + 1]) & 0x04)))   // CD/0476-0487 -> CD/0E61
        { battleFxPalRecordArm(s, ROM_FX_PALREC_TEARDOWN); if (g_fxTeardownPreNmi && (s[BR_PAL_RECORD_COMMIT] & 0x80)) g_fxPalArmedPreNmi = 1; }
    }
  }
  // CD/048F JSR CD/0CF6, after CD/048C's `JSR CD/3E75` -- a wait, so the NMI that copies the staging into the live
  // records (D1/E7AF) is the next frame's: a step run ahead of this tick's NMI head stages after it.
  // battle_picture_lags.md.
  if (h->fxTeardownLong && t == P + 1) { if (g_fxTeardownPreNmi) g_fxShadowStageDue = 1; else battleShadowStage(s); }
  // CD/0497-04A1 follow CD/0492-0494's wait (`JSR CD/3E75`), so on the main loop's CD/0453 they run after that frame's
  // NMI: its CF/E3C0 uploads the page before CD/0E23 puts colours 24-31 back, and its CD/1609 still sees `$CCEA`.
  // battle_picture_lags.md.
  if (t == (h->fxTeardownLong ? P + 16 : P)) { if (g_fxTeardownPreNmi) g_fxTdTailDue = 1; else battleFxTeardownTail(s); }
  if (t + 1 >= (h->fxTeardownLong ? P + 17 : P + 1)) {
    h->fxTeardownT = 0;                                            // CD/04A2's frame done: CD/0009 returns
    if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battle-fx-teardown f%d done (%s path)\n", h->frames, h->fxTeardownLong ? "full" : "short");
    return 0;
  }
  return 1;
}
// D1/F426 (JSL from CD/09BB, every frame): the effect lock. While $CFFF is set the first pass saves the eight objslot
// mode bytes ($0520 + 12k -> $CD2F + k, D1/F411) and parks every record whose mode has bit 7 or is 1x (mode := 0,
// D1/F43C-F453), once ($CE12); when it drops, the modes are restored from the save (D1/F457).
// battle_effect_lock_park.md.
void battleObjSlotPark(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[BR_EFFECT_LOCK]) {
    if (s[BR_EFFECT_LOCK_LATCH]) return;                                         // D1/F431-F434
    s[BR_EFFECT_LOCK_LATCH]++;                                                   // D1/F436
    for (int k = 0; k < 8; k++) s[BR_OBJSLOT_MODE_SAVED + k] = s[BR_OBJSLOT_REC + k * 12];          // D1/F411-F423
    for (int k = 0; k < 8; k++) { int m = s[BR_OBJSLOT_REC + k * 12];                 // D1/F43C-F453: `LDA $0520,X / BMI ->F449 /
      if ((m & 0x80) || (m & 0xF0) == 0x10) s[BR_OBJSLOT_REC + k * 12] = 0; }         //   AND #F0 / CMP #10 / BNE ->F44C / F449 STZ $0520,X`
  } else {
    if (!s[BR_EFFECT_LOCK_LATCH]) return;                                        // D1/F457-F45A
    s[BR_EFFECT_LOCK_LATCH] = 0;                                                 // D1/F45C
    for (int k = 0; k < 8; k++) s[BR_OBJSLOT_REC + k * 12] = s[BR_OBJSLOT_MODE_SAVED + k];          // D1/F45F-F470
  }
}
// FD/E39C (JSL FD/FFF7 from CD/09BF), every frame: the objslot records $0520..$05AF. The body is shared (src/core/room/objslot.c,
// CtObjSlotService, the one the field's VM pass ticks for op 0x88's `88 4x` / `88 5x` records). What stays here is the
// battle's view of it: the arena composite has no per-word identity, so it reads the live page $7E:2200 as one factor
// per 16-word palette (h->palK / h->palKind), taken for any palette a record's range covers whole (the attract's Zombor
// flash `80 12 B0`, CGRAM $10..$7F, is covered by records 8 and 9 together).
static void battleObjSlotRange(void* ctx, int dst, int cnt, int k, int kind) {
  CtBattleHost* h = (CtBattleHost*)ctx;
  // Mode 4's sub-modes 1-6 (CT_OBJSLOT_KIND_WHITE) write the live page itself, which the arena reads word for word, but
  // are no single factor of the base page: the view below is read only for the OBJ palettes (battleFleeObjPal), and no
  // PC action's program puts such a record on them. Reported once if one ever does, rather than drawn as a guess.
  if (k >= 0 && (kind & CT_OBJSLOT_KIND_WHITE)) {
    static int said = 0;
    if (dst + cnt > 0x80 && !said) { said = 1;
      fprintf(stderr, "objslot: mode 4 sub-mode %d over CGRAM %02X+%02X reaches the OBJ palettes -- not in the one-factor view\n",
              kind & 7, dst, cnt); }
    return;
  }
  for (int p = 0; p < 16; p++)
    if (p * 16 >= dst && p * 16 + 16 <= dst + cnt) { h->palK[p] = k; h->palKind[p] = (k < 0) ? 0 : kind; }
}
// The colour modes run here too: FD/E39C dispatches modes 1, 2, 3 and 8 (FD/E437 / E532 / E4E8 / E485) on the wrap with
// no gate (3DE3ED-3DE422), in the fight as on the field. E.g. Lucca's Hypno Wave arms record 11 `30 19 02 10 .. 04`
// (mode 3, CGRAM $19-$1B up one every four frames: the BG3 rings widening outwards).
void battleObjSlotFrame(CtBattleHost* h) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  CtObjSlotIo io = { h->mem, battleObjSlotRange, h, battleFleeProgTraceOn() ? "fleeobj" : NULL, h->frames, 1, rom, romLen };
  CtObjSlotService(&io);
}
// Under the rule (NMI-on work never costs frames, see docs/DECISIONS.md, 2026-09-30; CT_ORACLE_NMION_HOLD=0 turns it off
// for measurement): C1/0000's setup CPU (CF/FB97's clear .. CC/EECB) costs nothing, and what is left is the ROM's own
// wait: CC/F058 `INC $98CA`, then CC/F05B waits for $98CA = 4 (the NMI's staged uploads CC/E000, steps 1-3, one an
// NMI), then the #08 post and the seed: 1 + apu + 3 frames. A --battletest fixture (no post priced) moves by 11 frames.
int battleRuleNmiOnHold(void) {
  return fieldRuleNmiOnHold();
}
// The combatants' OAM, as the compose built it and as the NMI uploaded it (disasm/notes/battle_picture_lags.md). The
// frame service runs the walk stepper, the part link, then the compose (CF/E748 `JSR CF/EFAF`, CF/E761 `JSR CF/F9D3`,
// CF/E778 `JSR CF/E83A` behind `$A028`) before the frame's main-loop iteration, and the next NMI ships the mirror
// $0700 (CF/E300-E330): a foot the stepper moves in frame F is on the screen in F + 1, a pose the main loop sets in F
// + 2. The port keeps the fight's state at the compose (battleOamCompose) and hands that copy over at the next NMI
// head (battleOamUpload); CtBattleOamShown gives the picture the uploaded copy, with the host's own "as uploaded"
// members taken from the live host (the afterimage's entries stay the copy's).
static CtBattleHost gOamCmpHost, gOamShownHost;
static uint8_t gOamCmpMem[0x10000], gOamShownMem[0x10000];
static const CtBattleHost* gOamOwner;
static int gOamCmpOn, gOamShownOn, gOamCmpF = -1;
void battleOamReset(const CtBattleHost* h) { gOamOwner = h; gOamCmpOn = gOamShownOn = 0; gOamCmpF = -1; }
// The cells' OBJ priority (`$99B5 + cmb`, CF/EB1E's `$9930,X | $99A9,X`) is written after the compose in the
// cartridge's frame by both of its writers -- a background program's op 0F (CD/2B5C `LDX $CD00 / STZ $99B5,X`, the
// runner CD/1609) and the anim-script's D9 / DA (the main loop) -- so the page's copy takes the bytes the tick began
// with (battleOamPrioBefore). So does the action gate the compose's per-combatant entry tests before the status icons
// (CF/EDB8-EDC0 `LDA $A013 / BNE / LDA $A0FE / BNE / JMP CF/EE2C`; the main loop's C1:40A9 `INC $A013`): the tick's
// head keeps the two bytes. battle_picture_lags.md.
static uint8_t gOamPrio[11]; static int gOamPrioF = -1; static const CtBattleHost* gOamPrioOwner;
static uint8_t gOamGateA013, gOamGateA0FE;
// ...and the hidden flags `$9FF7,X` the compose reads (CF/EAD7 `LDA $9FEB,X`, the shadow's CF/EA8F, the afterimage's
// CF/E9CB; X = cmb + $0C). Their writers all come after the compose in the cartridge's frame -- a script's ops 29 / 2A
// / 5E / 5D (C1/5844, C1/5879, C1/5D12, C1/5CF1) and the background program's op 80 1B (CD/2A8B, after the NMI's
// line-64 wait CD/09AA; the compose is CD/0997's `JSL C1/000C`) -- so the mirror of a frame holds the flags the frame
// before left. battle_picture_lags.md.
static uint8_t gOamGateHid[11];
// ...and the cells' palette field `$993C,X` (CF/EB1E's `$9930,X`): every writer comes after the compose in the frame --
// the script's flash ops 69 / 6A (C1/5DFC, C1/5E17, C1/5EA3-5ED4), the background program's op C9 (CD/1B82, after the
// line-64 wait), the death CF/FE59 (C1/881C, the main loop) and the boot's CC/E6FD / CC/EAB2 -- so the mirror holds the
// byte the frame before left, as the painter's h->objPalCmp does. MEASURED, gato-attack (tools/battle_oam_cmp.py): the
// live byte put the flash's palette a frame early on the OAM (f481 attribute 38 for the cartridge's 3A).
static uint8_t gOamPal[11];
void battleOamPrioBefore(const CtBattleHost* h) {
  memcpy(gOamPrio, h->mem + BR_OBJ_PRIORITY, sizeof gOamPrio); gOamPrioOwner = h; gOamPrioF = h->frames;
  memcpy(gOamPal, h->mem + BR_OBJ_PALETTE, sizeof gOamPal);
  gOamGateA013 = h->mem[BR_ACTION_ACTIVE]; gOamGateA0FE = h->mem[BR_OUTCOME_STAGED];
  memcpy(gOamGateHid, h->mem + BR_HIDDEN, sizeof gOamGateHid);
}
// The effect objects' and the number rows' bytes the compose reads (CF/EDB8-EDF6, CF/EE9F, CF/EEEB) whose writers are the
// main loop's, after the compose in the cartridge's frame: the objects' animation service CC/F278 (C1/40B9: the dwell
// `$A1B0`, the offsets `$A260/$A270`, the frame `$A2C0`), the script's ops 6E-71 (`$A1D8`), 73 / 74 (`$A3DF`), D9 / DA
// (`$AB5F`) and ShowDamage (C1/5ADB: `$A3D1`, the rows `$922D-$92E7` and `$A3D4`). MEASURED, the rule's cartridge,
// marle-heal (tools/battle_oam_cmp.py): `$A2C0` takes CC:F358's store at f1372 and the frame is on the OAM of f1374;
// `$A3D1` = 0 by C1:5CEC at f581 and the row is still on the OAM of f582. The port runs the IRQ chain's movers and the
// popup animator (CF/E781) before its main-loop step in the same tick, so battleAscTick latches these bytes between the
// two (battleOamMainLoopHead) and the compose's copy takes them from there. (The points `$A240/$A250` are the chain's
// CF/ECC2 and stay the copy's; the orbit's `$A3DF` depth, CF/F7FC, is the chain's and is in the latch.)
static const struct { uint16_t a, n; } kOamMainLoopBytes[] = {
  { BR_FX_OBJ_DWELL, 8 }, { BR_FX_OBJ_SHOWN, 8 }, { BR_FX_OBJ_FRAME, 8 }, { BR_FX_OBJ_FRAME_DX, 16 },
  { BR_FX_OBJ_FRAME_DY, 16 }, { BR_FX_OBJ_PRIORITY, 8 }, { BR_FX_OBJ_ORDER, 0x58 }, { BR_SHOWDAMAGE_STATE, 1 },
  { BR_POPUP_ROW_ON, 11 }, { BR_POPUP_OAM, 0xBB },
};
static uint8_t gOamMlMem[0x10000]; static int gOamMlF = -1; static const CtBattleHost* gOamMlOwner;
void battleOamMainLoopHead(const CtBattleHost* h) {
  for (size_t k = 0; k < sizeof kOamMainLoopBytes / sizeof *kOamMainLoopBytes; k++)
    memcpy(gOamMlMem + kOamMainLoopBytes[k].a, h->mem + kOamMainLoopBytes[k].a, kOamMainLoopBytes[k].n);
  gOamMlOwner = h; gOamMlF = h->frames;
}
void battleOamCompose(CtBattleHost* h) {                    // CF/E778 JSR CF/E83A (the caller tests `$A028`)
  if (gOamOwner != h) battleOamReset(h);                           // (another host: nothing of it shipped yet)
  gOamCmpHost = *h; memcpy(gOamCmpMem, h->mem, sizeof gOamCmpMem); gOamCmpOn = 1; gOamCmpF = h->frames;
  if (gOamMlOwner == h && gOamMlF == h->frames)                    // (the bytes the frame's main loop then rewrote: above)
    for (size_t k = 0; k < sizeof kOamMainLoopBytes / sizeof *kOamMainLoopBytes; k++)
      memcpy(gOamCmpMem + kOamMainLoopBytes[k].a, gOamMlMem + kOamMainLoopBytes[k].a, kOamMainLoopBytes[k].n);
  if (gOamPrioOwner == h && gOamPrioF == h->frames) {
    memcpy(gOamCmpMem + 0x99B5, gOamPrio, sizeof gOamPrio);
    memcpy(gOamCmpMem + BR_OBJ_PALETTE, gOamPal, sizeof gOamPal);   // (the cells' palette field: the frame before's)
    gOamCmpMem[BR_ACTION_ACTIVE] = gOamGateA013; gOamCmpMem[BR_OUTCOME_STAGED] = gOamGateA0FE;   // (CF/EDB8's gate: the frame before's)
    memcpy(gOamCmpMem + 0x9FF7, gOamGateHid, sizeof gOamGateHid);   // (the hidden flags: the frame before's)
  }
  // The draw list's front flags `$A5CD + cmb` (CF/E855 `LDA $A5C1,Y`) and presence bytes `$96F5 + cmb` (CF/E845 `LDA
  // $96E9,Y`) as the tick's head found them (h->frontCmp / presCmp, battleTickBody, the painter's): their writers are the
  // main loop's, after the compose -- ops 27 / 28 C1:5824 for the flags. MEASURED on the rule's cartridge, the attract's
  // fight 0AD (--monitor 7EA5CD --writer): C1:5824 at f1912 / f1917 / f2043 / f2048 and each change on the shipped OAM
  // of the frame after next (f1913's still without cmb 2's front entry); the copy's live bytes put it a frame early.
  // battle_oam_build.md sec. 5 item 8.
  memcpy(gOamCmpMem + BR_FRONT_ENTRY, h->frontCmp, sizeof h->frontCmp);
  memcpy(gOamCmpMem + BR_PRESENT, h->presCmp, sizeof h->presCmp);
}
// battleAdvanceAction is both halves of an action's frame: the service's engines (CF/EC78's feet, the trail, the
// effect objects) and the main loop's script with its pose machine (C1/423A -> C1/42C4, whose C1/4307 `JSR C1/1C4A`
// publishes `$9907,X`). The script's poses are the main loop's, so the mirror of this frame holds the ones the frame
// before left: battleOamPosesBefore keeps them from ahead of the action's step and battleOamPosesKeep puts them back
// into the compose's copy. So is the ground shadow's flag `$A5D8,X` (ops D0 / D1, h->ascShadow; the compose's
// CF/EA8A); the hop's offset `$A4AF` is the service's own (CF/F158-F18B) but for a script's ops C4 / C5.
// battle_picture_lags.md.
static uint8_t gOamPrePub[0x26]; static int gOamPreAscOn; static int gOamPreAscPose[11]; int gOamPreF = -1;
uint8_t gOamPreShadow[11]; CtFxPopup gOamPrePopups[CT_BATTLE_FX_POOL]; uint8_t gOamPreX[11], gOamPreY[11];
static int gOamPreLadder[3];
static uint8_t gOamPreCellOfs[11 * 16];                            // $9F47.. the cell offsets the same gathers write
const CtBattleHost* gOamPreOwner;
void battleOamPosesBefore(const CtBattleHost* h) {
  if (gOamPreOwner == h && gOamPreF == h->frames) return;          // (the frame's first caller: the state its main thread found)
  gOamPreOwner = h;
  memcpy(gOamPrePub, h->mem + BR_PUBLISHED_POSE, sizeof gOamPrePub);          // $9907.. the published poses, $9922.. their deferrals
  memcpy(gOamPreCellOfs, h->mem + BR_CELL_OFFSET, sizeof gOamPreCellOfs);   // ...and the cell offsets C1/1F6E wrote with them
  gOamPreAscOn = h->ascOn; for (int c = 0; c < 11; c++) gOamPreAscPose[c] = h->ascPmPose[c];
  for (int c = 0; c < 11; c++) gOamPreShadow[c] = (uint8_t)h->ascShadow[c];
  memcpy(gOamPrePopups, h->popups, sizeof gOamPrePopups);
  memcpy(gOamPreX, h->mem + BR_FOOT_X, 11); memcpy(gOamPreY, h->mem + BR_FOOT_Y, 11); gOamPosScript = 0; gOamFxPosScript = 0;
  gOamHopScript = 0;                                               // (its pre-step values: taken at the op)
  for (int c = 0; c < 3; c++) gOamPreLadder[c] = h->pcLadderPose[c];   // (the ladder's own copy of what it published)
  gOamPreF = h->frames;
}
void battleOamPosesKeep(const CtBattleHost* h) {
  if (gOamOwner != h || !gOamCmpOn || gOamPreOwner != h || gOamPreF != h->frames) return;
  memcpy(gOamCmpMem + 0x9907, gOamPrePub, sizeof gOamPrePub);
  memcpy(gOamCmpMem + BR_CELL_OFFSET, gOamPreCellOfs, sizeof gOamPreCellOfs);
  gOamCmpHost.ascOn = gOamPreAscOn; for (int c = 0; c < 11; c++) gOamCmpHost.ascPmPose[c] = gOamPreAscPose[c];
  for (int c = 0; c < 11; c++) gOamCmpHost.ascShadow[c] = gOamPreShadow[c];   // D0 / D1: the script's
  for (int c = 0; c < 3; c++) gOamCmpHost.pcLadderPose[c] = gOamPreLadder[c];  // C1/36F6: the entrance / victory ladder's publish
  // The numbers are a frame behind as well, spawn and rise: the script's ShowDamage spawns them (C1/5B3B-5CD4, the main
  // loop) and the animator CF/E781 steps their rows in the staging table `$922E..`, not in the mirror -- a step of
  // row r is on picture r + 3 like a pose (the forest's hit on Crono: `$A3D2` 01 on row f520, the number first on the
  // cartridge's f522 and still there on f523; its bounce on f527-f533; gone on f579).
  memcpy(gOamCmpHost.popups, gOamPrePopups, sizeof gOamPrePopups);
  // ...and the foot a script's teleport writes (ops 19 / 1A / 1B end in C1/561F `STA $1D0C,X / STA $1D23,X`): the main
  // loop's, where a slide's steps are the service's (CF/F13F / CF/F149) and stay the frame's. battle_picture_lags.md.
  for (int c = 0; c < 11; c++)
    if (gOamPosScript & (1 << c)) { gOamCmpMem[BR_FOOT_X + c] = gOamPreX[c]; gOamCmpMem[BR_FOOT_Y + c] = gOamPreY[c]; }
  // ...and an effect object's point a script's teleport wrote (C1/5652-5664, battle_script_place.c gFxPosScript: the painter's
  // fxObjCmp keeps the same): the compose CF/EEEB read `$A240` / `$A250` before it. MEASURED on the rule's cartridge,
  // the attract's fight 087: C1:565F moves object 1 from (7F,23) to (88,39) at f7562, and the OAM of f7563 lays it at
  // the old point plus its offsets (63,F1); the copy's live point put it at (6C,07). battle_oam_build.md sec. 5.
  for (int o = 0; o < 8; o++)
    if (gOamFxPosScript & (1 << o)) {
      gOamCmpMem[BR_FX_OBJ_X + 2 * o] = (uint8_t)gOamFxPreX[o]; gOamCmpMem[BR_FX_OBJ_X + 1 + 2 * o] = (uint8_t)(gOamFxPreX[o] >> 8);
      gOamCmpMem[BR_FX_OBJ_Y + 2 * o] = (uint8_t)gOamFxPreY[o]; gOamCmpMem[BR_FX_OBJ_Y + 1 + 2 * o] = (uint8_t)(gOamFxPreY[o] >> 8);
    }
  // ...and the offset `$A4AF` a script's op C4 / C5 steps (C1/6F9A: `LDA $A4AF,X / CMP $80 / BEQ / CLC / ADC $81 / STA
  // $A4AF,X`, C1/6FC9 and its target-list twin C1/6FE1): the main loop's too, where a slide's hop is the service's
  // (CF/F158-F18B) and stays the frame's. battle_picture_lags.md.
  for (int c = 0; c < 11; c++)
    if (gOamHopScript & (1 << c)) { gOamCmpHost.ascHopY[c] = gOamPreHop[c]; gOamCmpMem[BR_DRAW_OFFSET_Y + c] = (uint8_t)gOamPreHop[c];   // (THE SCRIPT'S HOP)
                                    gOamCmpMem[BR_DRAW_OFFSET_X + c] = gOamPreHopX[c]; }                                                     // (and op 2B's X)
  // (the hidden flags `$9FF7,X` are the tick head's, battleOamPrioBefore: a script's ops and the runner's op 80 1B alike)
}
void battleOamComposeIfNone(CtBattleHost* h) {
  if (h && h->mem && !h->composeHeld && !(gOamOwner == h && gOamCmpF == h->frames)) { battleOamCompose(h); battleOamPosesKeep(h); }
}
static void battleOamUpload(const CtBattleHost* h) {               // CF/E300-E330, the NMI's
  if (gOamOwner != h || !gOamCmpOn) return;
  gOamShownHost = gOamCmpHost; memcpy(gOamShownMem, gOamCmpMem, sizeof gOamShownMem); gOamShownOn = 1;
  // (the fade factors the sprites' colours are scaled by -- palK, the page FD/E39C rewrote -- are the copy's own: the
  //  port's compose comes after its objslot service, and CF/E3C0 uploads that page at this NMI)
}
// The OAM the NMI ships, for the picture (field_bpieces_oam.c: the sprites' tiles and colours come from it) and for
// CT_BATTLE_OAMBUILD=<file>, its check. At each NMI head the mirror $0700-$091F the ROM would ship is
// built from the compose's copy (battle_oam.c CtBattleOamBuild: CE/F066 + CF/E83A) into an image of this check's own,
// kept from frame to frame as the mirror is (the park rewrites only the Y bytes and the high table); a frame whose
// main loop ran a program's sprite cloud (CD/2BFC, after the compose: h->fxCloudRan) gets that op's two MVPs on the
// image and the cloud's entries 4-19 and $0901-$0904 from the live page. One record a frame: the battle frame (int32
// LE, bit 30 set when the NMI ships no OAM: CtBattleNmiUploads) and the 0x220 bytes. tools/battle_oam_cmp.py grades it against the oracle's OAM (disasm/notes/battle_oam_build.md).
// The image is kept (CtBattleOamShipped, battle_oam_check.h): the last one an NMI shipped, with what laid each entry,
// for the picture that NMI's copy paints and its checks (CT_BATTLE_PIECESCMP). disasm/notes/battle_oam_build.md sec. 8.
static uint8_t gShipImg[0x220], gShipTag[128];
static const CtBattleHost* gShipOwner;
static int gShipF = -1;
CtBattleOamShip CtBattleOamShipped(const CtBattleHost* live) {
  if (!live || live != gShipOwner || gShipF < 0) return (CtBattleOamShip){ -1, NULL, NULL };
  return (CtBattleOamShip){ gShipF, gShipImg, gShipTag };
}
static void battleOamBuildCheck(const CtBattleHost* h) {
  static const char* path = (const char*)1; static FILE* fo; static uint8_t img[0x220], tag[128];
  static const CtBattleHost* owner; static int builtF = -1, tagF = -1;
  if (path == (const char*)1) { path = getenv("CT_BATTLE_OAMBUILD"); if (path && *path) fo = fopen(path, "wb"); }
  if (!h || !h->mem || gOamOwner != h || !gOamCmpOn) return;
  if (owner != h) { owner = h; builtF = -1; memcpy(img, h->mem + BR_OAM_MIRROR, sizeof img); memset(tag, 0, sizeof tag);
                    CtFightListBegin(); tagF = -1; gShipOwner = NULL; gShipF = -1; }
  // The mirror is the fight's only once its frame service has run: CD/0C95 dispatches the NMI on `$7E` (CD:0C83 = 09F1,
  // 088D, 088D), which CD:039D sets to 01 at the band's arm (battleBootBandArm), and CD/088D ships the mirror (CD/08B4
  // -> CF/E300) BEFORE it composes (CD/0989-0997 -> CF/E83A). So the arm frame's NMI ships `$0700` as the boot left it --
  // the field's entries -- and the first compose is that NMI's own. MEASURED on the rule's cartridge (gato_wait, --monitor
  // 7E007E:1,7E0710:4 --writer, --hookpc CFE300 / CFE83A): `$7E` = 01 by CD:039D at f278, the first CF/E300 and the
  // first CF/E83A both at f279 (`$0710` 20 E0 88 31 -> 7E 60 08 3A by CF:EB60), the OAM changes at f280. A copy the
  // port took before the arm (battleOamComposeIfNone on a boot frame, for the picture's sake) is no CF/E83A run: the
  // image is the WRAM mirror as it stands. battle_oam_build.md sec. 5 item 1.
  if (gOamCmpF < battleBootBandArm(h)) { memcpy(img, h->mem + BR_OAM_MIRROR, sizeof img); builtF = gOamCmpF; }
  else if (builtF != gOamCmpF) { CtBattleOamBuild(gOamCmpMem, &gOamCmpHost, img); builtF = gOamCmpF; }
  if (tagF != builtF) {                                          // (what laid each entry: the pieces check's)
    if (gOamCmpF < battleBootBandArm(h)) { memset(tag, 0, sizeof tag); CtFightListBegin(); }
    else if (!gOamCmpHost.composeHeld) memcpy(tag, CtBattleOamBuildTags(), sizeof tag);
    tagF = builtF;
  }
  if (h->fxCloudRan) {                                            // CD/2BFC's MVPs (battle_fx_ops.c op 80 09), then its records
    memmove(img + 0x50, img + 0x10, 0x1B0);
    memmove(img + 0x205, img + 0x201, 0x1B);
    memcpy(img + 0x10, h->mem + BR_FX_CLOUD_OAM_X, 0x40);
    memcpy(img + 0x201, h->mem + BR_OAM_HIGH_TABLE + 1, 4);
    memmove(tag + 20, tag + 4, 108); memset(tag + 4, CT_BOAMTAG_CLOUD, 16);
    CtFightListCloud();
  }
  if (CtBattleNmiUploads(h)) { memcpy(gShipImg, img, sizeof img); memcpy(gShipTag, tag, sizeof tag); gShipOwner = h; gShipF = gOamCmpF;
                                CtFightListShip(); }
  if (!fo) return;
  int32_t f = h->frames | (CtBattleNmiUploads(h) ? 0 : 0x40000000);   // (bit 30: this NMI ships nothing, CF/E300's gates)
  uint8_t fb[4] = { (uint8_t)f, (uint8_t)(f >> 8), (uint8_t)(f >> 16), (uint8_t)(f >> 24) };
  fwrite(fb, 1, 4, fo); fwrite(img, 1, sizeof img, fo); fflush(fo);
}
int CtBattleOamShown(const CtBattleHost* live, CtBattleHost* out, const uint8_t** mem) {
  if (!live || !out || !mem || gOamOwner != live || !gOamShownOn) return 0;
  *out = gOamShownHost; out->mem = gOamShownMem; *mem = gOamShownMem;
#define OAM_LIVE(m) memcpy(&out->m, &live->m, sizeof out->m)
  OAM_LIVE(fxWinSel); OAM_LIVE(fxWinTbl); OAM_LIVE(fxCgram);
  OAM_LIVE(fxOamCloud); OAM_LIVE(fxOamCloudHi); OAM_LIVE(fxOamCloudOn);
  OAM_LIVE(objPalShown); OAM_LIVE(shadowAttrShown); OAM_LIVE(fxScriptFlashMask); OAM_LIVE(dissolveStepShown); OAM_LIVE(dissolvePktShown);
  OAM_LIVE(fxObjShown); OAM_LIVE(fxObjMatShown); OAM_LIVE(fxObjGateShown);
  OAM_LIVE(brkOamShown); OAM_LIVE(brkOnShown); OAM_LIVE(handOamShown); OAM_LIVE(handVisShown); OAM_LIVE(handPageShown);
  OAM_LIVE(stripVram); OAM_LIVE(msgStripVram); OAM_LIVE(msgStripLive);
  // The single-victim view of a script's flash (flashTarget / fxFlashPal / flashLeft) is a projection of objPalShown
  // like the mask: as uploaded. Left the copy's, the white outlived the mask by a picture (the forest's Hetake on
  // Crono: `$993C` 08 on row f457 and 0A on row f473, both sides; white on the cartridge's f460-f475, and through
  // the port's f475 where its diagonal ends it on f474). A flash no script owns keeps the copy's timing.
  if (live->ascOwnsFlash || out->ascOwnsFlash) { OAM_LIVE(flashTarget); OAM_LIVE(fxFlashPal); OAM_LIVE(flashLeft); }
#undef OAM_LIVE
  return 1;
}
// The strip's NMI upload (disasm/notes/battle_hud_upload_pipeline.md sec. 1): D1/E77C -> CD/0C95 -> CD/088D with the
// fight's NMI (`$7E` = 1 / 2), `$CE0F` = 0 and no Start pause (`$CD02`, CD/08AF): CD/08B4 JSL C1/0009 = JML CF/E300,
// whose CF/E334-E37D DMAs the posted text image x $180 to VRAM $7820, `STZ $A0`, and CF/E37F-E3C0 with the flag
// `$99E2` $00:0B40 x $180 to $7A00. A post of main-loop frame P is on the port's picture of frame P. Rows 0 and 7..8
// keep the boot's image.
static const CtBattleHost* g_stripHost;
void battleStripNmiUpload(CtBattleHost* h) {
  uint8_t* s = h->mem;
  g_stripHost = h;
  if (h->frames < battleBootBandArm(h)) return;                    // `$7E` = 0: CD/09F1
  if (s[BR_VRAM_POST_WIDE] || s[BR_PAUSED]) return;                              // CD/088D-0890 / CD/08AF-08B2
  if (s[BR_STRIP_TEXT_POST_REQ]) {                                                 // CF/E334
    int src = s[BR_TEXT_POST_SRC_LO] | (s[BR_TEXT_POST_SRC_HI] << 8);                        // bank $00 ($0CC0 / $0E80, the WRAM mirror) or $7E ($A6E1)
    for (int i = 0; i < 0x180; i++) h->stripVram[0x40 + i] = s[(src + i) & 0xFFFF];
    s[BR_STRIP_TEXT_POST_REQ] = 0;                                                 // CF/E37D
  }
  if (s[BR_STRIP_UPLOAD_REQ]) {                                                 // CF/E37F
    memcpy(h->stripVram + CT_BSTRIP_FRAME_OFS, s + BR_STRIP_FRAME, 0x180);
    s[BR_STRIP_UPLOAD_REQ] = 0;                                                 // CF/E3C0
  }
}
// The strip at the boot: C1/0023-0027 (`JSL CC/E2E4`, the stager, then `JSR C1/0299`, the rebuild: names, HP, MP, the
// gauges and the enemy names, before any seat is queued), and the boot NMI's step machine (`$98CA`, CC/F058) uploading
// the result: CC/E0AF step 2 ($0CC0 x $780 to $7820 and $7E:81BD x $40 to $7800, row 0), CC/E1B0 step 3 ($0B40 x $180
// to $7A00). Also the stager's party names CC/E5F3-E6B3 (`$2C23 + CC/F846[char]` x 5 into $9403 + 5 x seat; Frog's
// seat x 5 in `$A0FF`, Magus' seat in `$A115` with `INC $A117`), each seat's name through C1/01A9 into $9412 +
// CC/F837[seat] (five codes and the five above them), and FD/B93B-B953: `$99DD,X := $AFAB,X`, `$9F22,X := $AFAB,X`.
void battleStripBoot(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int seat = 0; seat < 3; seat++) {                           // CC/E5F3-E64B
    uint8_t c = s[BR_PARTY_CHAR_ID + seat];
    if (c & 0x80) continue;                                        // CC/E5FE BMI
    c &= 7;
    if (c == 4) { s[BR_FROG_SEAT_X5] = (uint8_t)seat; s[BR_FROG_SEAT_X5 + 1] = 0; }      // CC/E604-E606 STX $A0FF
    else if (c == 6) { s[BR_MAGUS_SEAT] = (uint8_t)seat; s[BR_MAGUS_SEAT + 1] = 0; s[BR_MAGUS_IN_PARTY]++; }   // CC/E60B-E612
    int x = bsRom8(ROM_CHAR_X6 + c);                         // CC/E615-E61A
    for (int i = 0; i < 5; i++) s[BR_SEAT_NAME + seat * 5 + i] = s[BR_CHAR_NAME + x + i];   // CC/E61B-E638
  }
  s[BR_FROG_SEAT_X5] = (uint8_t)((uint8_t)(s[BR_FROG_SEAT_X5] << 2) + s[BR_FROG_SEAT_X5]);    // CC/E64D-E656 (x5, 8-bit)
  for (int seat = 0; seat < 3; seat++) {                           // CC/E659-E6B5
    int y = bsRom8(ROM_SEAT_X5 + seat);
    for (int i = 0; i < 5; i++) s[BR_NAME_BUFFER + i] = s[BR_SEAT_NAME + y + i];
    s[BR_NAME_BUFFER + 5] = 0;
    bsNameRows(s);                                                 // CC/E686 JSR CC/F063
    int d = bsRom8(ROM_BS_CC(0xF837) + seat);
    for (int i = 0; i < 5; i++) s[BR_SEAT_NAME_ROWS + d + i] = s[BR_NAME_BUFFER + i];
    for (int i = 0; i < 5; i++) s[BR_SEAT_NAME_ROWS + d + 5 + i] = s[BR_NAME_ROW_ABOVE + i];
  }
  for (int seat = 0; seat < 3; seat++) { s[BR_ATB_GAUGE_TIMER + seat] = s[BR_ATB_TIMER + seat]; s[BR_ATB_BAR_MAX + seat] = s[BR_ATB_TIMER + seat]; }   // FD/B93B-B953
  bsRebuild(s);                                                    // C1/0027 JSR C1/0299
  memcpy(h->stripVram, s + BR_STRIP_TEXT_ROW0, 0x40);                          // CC/E0AF: row 0
  memcpy(h->stripVram + 0x40, s + BR_STRIP_TEXT, CT_BSTRIP_TEXT_SIZE - 0x40);   //   rows 1..8 (of the $780)
  memcpy(h->stripVram + CT_BSTRIP_FRAME_OFS, s + BR_STRIP_FRAME, 0x180);   // CC/E1B0
}
const uint8_t* CtBattleStripVram(const CtBattleHost* h) { return h ? h->stripVram : NULL; }
// Whether the NMI at the head of the next frame makes its uploads: CD/088D `LDA $7E:CE0F / BEQ` (set: CD/0893, no
// upload), CD/08AF `LDA $CD02 / BNE` (the Start pause), else CD/08B4 `JSL C1/0009` = `JML CF/E300` -- the OAM mirror
// (CF/E300-E330), the strip's image (battleStripNmiUpload). The boot's NMI (`$7E` = 0, CD/09F1) has no such call.
int CtBattleNmiUploads(const CtBattleHost* h) {
  if (!h || !h->mem || h->frames < battleBootBandArm(h)) return 0;
  return !(h->mem[BR_VRAM_POST_WIDE] || h->mem[BR_PAUSED]);
}
const uint8_t* CtBattleStripVramLive(void) { return g_stripHost ? g_stripHost->stripVram : NULL; }
// A WRAM-only fixture has no VRAM: the image is what the NMI would upload from it (the record's source, CF/E338, and
// $0B40, CF/E384), with row 0 from $81BD and rows 7..8 the boot's 2900 (CC/E4DC; the item list's $0E80 is row 8's
// source only at the boot).
void CtBattleStripVramSeed(const uint8_t* mem, uint8_t* out) {
  if (!mem || !out) return;
  memcpy(out, mem + BR_STRIP_TEXT_ROW0, 0x40);
  int src = mem[BR_TEXT_POST_SRC_LO] | (mem[BR_TEXT_POST_SRC_HI] << 8);
  if (src != 0x0CC0 && src != 0xA6E1 && src != 0x0E80) src = 0x0CC0;   // (a record never posted: the command level)
  memcpy(out + 0x40, mem + src, 0x180);
  for (int i = 0x1C0; i < CT_BSTRIP_TEXT_SIZE; i += 2) { out[i] = 0x00; out[i + 1] = 0x29; }
  memcpy(out + CT_BSTRIP_FRAME_OFS, mem + BR_STRIP_FRAME, 0x180);
}
int battleBootIntro(const CtBattleHost* h) {
  return battleBootBandArm(h) + 76 + CT_BATTLE_BOOT_CPU;
}
// The render layer's clock: the host draws GATO's dead-stand frame (deadStandFrame), the low-HP digits'
// blink (C1/0620's `$A110`, CF/E58A's 12-frame countdown) on the module's frames, calibrated on the pinned fixture boot (CT_BHUD_ARM_FRAME). When a fixture's pinned boot moves
// (battleBootBandArm) the clock moves with the fight; a boot whose upload is priced (bootApuFrames) keeps the module's
// frames. battle_boot_turns.md.
int CtBattleRenderClock(const CtBattleHost* h) {
  if (!h) return 0;
  if (h->renderFramesAbs || h->bootApuFrames > 0 || h->bootSyncFree || h->bootPostPending) return h->frames;   // (a seed rendered at a chosen frame: no boot ran)
  return h->frames + CT_BHUD_ARM_FRAME - battleBootBandArm(h);
}
