// battle_hud.c - the HUD strip of a fight: the band animator CD/05B2, the frame rows, the status icons, the bracket, the message window.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "rom_tables.h"
#include "bank7f_ram.h"
#include "battle_ram.h"
#include "romview.h"
#include "battle.h"
#include "vwf.h"         // C2/0003 / C2/0009: the message window's text
#include "battle_module.h"
#include "field_ram.h"
#include "menu_ram.h"

// ---- HUD strip band animator, CD/05B2 (battle_hud_band_anim.md) ----
// One step: `DEC $C86A,X / $C86D,X += 2 / DEC $C870,X` in each of the nine band tables at $7E:C867 (stride $2D); the NMI
// steps twice a frame (CD/08F5, CD/08F8). The tables are the battle's HDMA tables (CD/09F1 + CD/0AEE); CE/EE6E installs
// a preset from CE:F58E by nine `MVN $7E,$CE` of 0x1E bytes. battle_hud_band_anim.md, "Source notes".
void battleHdmaPreset(uint8_t* s, int idx) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || (long)(ROM_HDMA_PRESET_OFS + idx * 2 + 1) >= rl) return;
  #define CEW(a) (CtRomByte(rom, 0x400000L, (long)(a)) | (CtRomByte(rom, 0x400000L, (long)((a) + 1)) << 8))
  int x2 = CEW(ROM_HDMA_PRESET_OFS + (idx & 0xFF) * 2);                                   // CE/EE73
  static const uint16_t dst[9] = { BR_HDMA_TABLE(0), BR_HDMA_TABLE(1), BR_HDMA_TABLE(2), BR_HDMA_TABLE(3), BR_HDMA_TABLE(4), BR_HDMA_TABLE(5), BR_HDMA_TABLE(6), BR_HDMA_TABLE(7), BR_HDMA_TABLE(8) };
  long src[9];
  src[0] = ROM_HDMA_PRESET_BANDS; src[1] = ROM_HDMA_PRESET_BANDS + 2; src[2] = (s[BR_BATTLE_FLAGS_3] & 1) ? ROM_HDMA_PRESET_BAND2_ALT : 0x0EF592;   // CE/EE96-EEA8
  for (int k = 3; k < 9; k++) src[k] = 0x0EF594 + (k - 3) * 2;
  for (int k = 0; k < 9; k++) {
    long a = src[k] + x2; if (a + 1 >= rl) return;
    long from = ROM_BANK_CE | CEW(a);
    if (from + 0x1E > rl) return;
    CtRomCopy(s + dst[k], rom, 0x400000L, from, 0x1E);                                        // MVN $7E,$CE (A = 001D)
  }
  #undef CEW
}
// D1/F83D, JSL'd by the boot right after the preset (D1/F3FA): the HUD band's per-line COLDATA gradient at $C02F..$C14E,
// the blocks the presets' channel 5 points its band lines at. battle_boot_turns.md.
void battleHudBandRamps(uint8_t* s) {
  memset(s + BR_BAND_RAMP_REC, 0, 0x120);                                                  // D1/F84D-F856
  unsigned a = 0xE8AB, b = 0xE055;                                               // $53/$54, $55/$56
  for (int X = 0; X < 0x60; X += 4) {                                            // D1/F858-F88A
    s[BR_BAND_RAMP_REC + 2 + X] = (uint8_t)(a >> 8); s[BR_BAND_RAMP_REC + 0x62 + X] = (uint8_t)(b >> 8);
    s[BR_BAND_RAMP_REC + 0x61 + X] = 0x81; s[BR_BAND_RAMP_REC + 1 + X] = 0x01;
    a = (a - 0x55) & 0xFFFF; b = (b + 0x55) & 0xFFFF;
  }
  a = 0xE856; b = 0xE0AA;                                                        // D1/F88C-F89A
  for (int X = 0; X < 0x30; X += 4) {                                            // D1/F89C-F8CE
    s[BR_BAND_RAMP_REC + 0xC2 + X] = (uint8_t)(a >> 8); s[BR_BAND_RAMP_REC + 0xF2 + X] = (uint8_t)(b >> 8);
    s[BR_BAND_RAMP_REC + 0xF1 + X] = 0x81; s[BR_BAND_RAMP_REC + 0xC1 + X] = 0x01;
    a = (a - 0xAA) & 0xFFFF; b = (b + 0xAA) & 0xFFFF;
  }
  s[BR_BAND_RAMP_REC + 0xBE] = s[BR_BAND_RAMP_REC + 0x11E] = 0xE0;                                                  // D1/F8D0-F8E7
  s[BR_BAND_RAMP_REC + 0xBC] = s[BR_BAND_RAMP_REC + 0xBD] = s[BR_BAND_RAMP_REC + 0xBF] = 0; s[BR_BAND_RAMP_REC + 0x11C] = s[BR_BAND_RAMP_REC + 0x11D] = s[BR_BAND_RAMP_REC + 0x11F] = 0;
}
// CD/053C (one open step of the HUD band, dir +1) and CD/0577 (one close step, dir -1), over the nine tables:
// `DEC/INC $C86A,X` the gap above, `$C86D,X +-= 2` the band, `DEC/INC $C870,X` the gap below, X += $2D up to $195;
// then the two 16-bit words $C94F and $C8F5 -= 4 (open) / += 4 (close).
static void battleHdmaBandStep(uint8_t* s, int dir) {
  for (int X = 0; X < 0x195; X += 0x2D) {
    s[BR_HDMA_ENTRY1_LINES + X] = (uint8_t)(s[BR_HDMA_ENTRY1_LINES + X] - dir);
    s[BR_HDMA_TBL_BAND_LINES + X] = (uint8_t)(s[BR_HDMA_TBL_BAND_LINES + X] + 2 * dir);
    s[BR_HDMA_TBL_GAP_BELOW_LINES + X] = (uint8_t)(s[BR_HDMA_TBL_GAP_BELOW_LINES + X] - dir);
  }
  for (int k = 0; k < 2; k++) {
    int a = k ? 0xC8F5 : 0xC94F;
    int v = ((s[a] | (s[a + 1] << 8)) - 4 * dir) & 0xFFFF;
    s[a] = (uint8_t)v; s[a + 1] = (uint8_t)(v >> 8);
  }
}
static void battleHudAnimTick(CtBattleHost* h) {
  uint8_t* s = h->mem;
  uint8_t mode = s[BR_HUD_BAND_MODE];
  if (mode == 0) return;                                       // CD/05B5 BEQ -> idle
  if (mode & 0x80) {                                           // CD/05B7 BMI
    if (mode == 0xFF) {                                        // CD/05D0 CMP #FF: the open arm
      s[BR_HDMA_PRESET_BASE] = 0;                                           // CD/05D4 STZ $CA25 (+ JSL CE:EE6E installs
      battleHdmaPreset(s, s[BR_HUD_SIDE_INSTALLED]);                          //   CD/05D7 `LDA $CA22 / JSL CE:EE6E`
      s[BR_HUD_BAND_MODE] = 1;                                           //   the animating preset at once, not a request)
      return;                                                  // CD/05DE LDA #01 -> stepping; no step here
    }
    battleHdmaBandStep(s, -1);                                 // CD/05E5 JSR CD/0577
    if (--s[BR_HUD_BAND_STEPS] == 0) {                                    // CD/05E5 JSR CD/0577 (one close step) / DEC
      s[BR_HDMA_PRESET_BASE] = 0; s[BR_TILEMAP_UPLOAD_REQ]++;                              // CD/05ED STZ $CA25 / INC $CA24
      s[BR_HUD_BAND_MODE] = 0;                                           // CD/05F3 BMI -> 05FB STZ $CA1E (mode is $80,
    }                                                          //   so $CE16 is not cleared on this arm)
    return;
  }
  if (s[BR_HUD_BAND_STEPS] == 0) { s[BR_PAUSE_LOCK] = 0; s[BR_HUD_BAND_MODE] = 0; return; }   // CD/05BC BEQ -> 05F3: the open is over,
                                                               //   and the Start pause is allowed (CD/05F8 STZ $CE16)
  battleHdmaBandStep(s, +1);                                   // CD/05BE JSR CD/053C
  if (--s[BR_HUD_BAND_STEPS] == 0) { s[BR_HDMA_PRESET_BASE] = 2; s[BR_TILEMAP_UPLOAD_REQ]++; }        // CD/05BE one open step; CD/05C6 on the last:
}                                                              //   request preset 2 (the settled tables)

// ---- The strip's frame rows, $7E:0B40 (battle_hud_command_windows.md) ----
// BG1 rows 16..21 of the tilemap at VRAM $7800. C1/1C3A copies the base $D1:5800; C1/081E -> C1/0929 lays each enqueued
// seat's command window $D1:59FC over it. The battle writes $0B40 only where the ROM does (C1/1C3A, C1/0929, C1/0EA4,
// C1/1308, C1/1597).
void battleHudChromeBase(uint8_t* s) {                    // C1/1C3A: `LDA $D15800,X / STA $0B40,X`, X < $180
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (rom && rl >= ROM_HUD_FRAME_MAP + 0x180) CtRomCopy(s + BR_STRIP_FRAME, rom, rl, ROM_HUD_FRAME_MAP, 0x180);
}
static void battleHudChromeWindow(uint8_t* s, int dst, int skip) { // C1/0929: 6 rows of $D1:59FC at $0B40 + $82
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || rl < ROM_COMMAND_WINDOW_FRAME + 6 * 14) return;
  for (int r = 0; r < 6; r++)                                    // $84 != 0: `INX / INX` -- the first cell dropped
    CtRomCopy(s + BR_STRIP_FRAME + r * 0x40 + dst, rom, rl, ROM_COMMAND_WINDOW_FRAME + r * 14 + 2 * skip, 14 - 2 * skip);
}

// One host frame of the animator, the NMI's two calls. (The preset service D1/FE4C is not the NMI's: battleIrqFrame.)
void battleHudBandFrame(CtBattleHost* h) {
  if (h->mem[BR_HUD_BAND_MODE] == 0xFF) h->hudLiveOpen = 1;                       // CE:EE6E puts the animator's tables up
  battleHudAnimTick(h); battleHudAnimTick(h);                           // CD/08F5 + CD/08F8
}
// The fight's V-IRQ, D1/FE97 (re-armed by D1/E792): on an EVEN `$7C` it runs the preset service D1/FE4C, on an odd one
// FD's service (`JSL FD/FFFD`, not under the Start pause). D1/FE4C installs the preset (`JSL CE:EE6E`) on a changed side
// `$CA21` or a request `$CA24`, at the bottom of the picture: the tables show from the next frame.
// battle_hud_band_anim.md.
void battleIrqFrame(CtBattleHost* h) {
  if (!h || !h->mem || !battleFightNmiOn(h)) return;                    // (D1's NMI is what arms it)
  uint8_t* m = h->mem;
  if (m[BR_NMI_FRAME_COUNT] & 1) return;                                              // D1/FEC4-FEC8
  if (m[BR_HUD_SIDE_WANTED] == m[BR_HUD_SIDE_INSTALLED] && !m[BR_TILEMAP_UPLOAD_REQ]) return;                     // D1/FE4C-FE52, D1/FE59-FE5C
  battlePresetKeepOld(h);                                               // (this frame's picture is above the IRQ's line)
  m[BR_HUD_SIDE_INSTALLED] = m[BR_HUD_SIDE_WANTED];                                                // D1/FE54 (the changed side; as it was on the `$CA24` arm)
  battleHdmaPreset(m, (m[BR_HDMA_PRESET_BASE] + m[BR_HUD_SIDE_INSTALLED] + m[BR_MSG_WINDOW_PRESET]) & 0xFF);      // D1/FE5E-FE69
  m[BR_TILEMAP_UPLOAD_REQ] = 0;                                                        // D1/FE6D
  h->hudLiveOpen = 0;                                                   // (the settled tables are up)
}

// ---- Status-icon machine (battle_status_render.md sec. 3) ----
// All state is the ROM's RAM: $A441,X the scanned icon state (C1/2F97: FF = none), $A44C,X the dispatch latch,
// $A48E,X armed, $A4D0,X the record group, $A4C5,X the period, $A4BA,X the frame timer, $A4DB,X the 4-step cursor.
static void battleIconTrace(CtBattleHost* h, int cmb, const char* ev) {
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  fprintf(stderr, "icon f%d cmb%d %s state=%02X latch=%02X on=%d grp=%02X per=%d tmr=%d cur=%02X" CT_BATTLE_NL,
          h->frames, cmb, ev, s[BR_STATUS_ICON_STATE + cmb], s[BR_STATUS_ICON_LATCH + cmb], s[BR_STATUS_ICON_ARMED + cmb], s[BR_STATUS_ICON_GROUP + cmb], s[BR_STATUS_ICON_PERIOD + cmb],
          s[BR_STATUS_ICON_TIMER + cmb], s[BR_STATUS_ICON_FRAME + cmb]);
}
// C1/2F97, the status scan of one combatant ($94), whole: $A440 := the pose class, $A441,Y := the icon state, and
// `$A0A8,X` / `$968C,X` for a doomed or fallen one (2FBD); an icon that is not the latched one ($A44C,Y) restarts the
// window ($968C,Y = FF). Callers C1/2E28 and C1/305C. Returns $A440. battle_status_render.md.
int battleStatusScan2F97(CtBattleHost* h, int cmb) {
  uint8_t* s = h->mem;
  if (cmb < 0 || cmb >= 11) return s[BR_STATUS_POSE_CLASS];
  if (!gRom || (long)(ROM_STATUS_SCAN_TBL + 4) > gRomLen) {      // (no ROM: the stores of the old evaluation)
    int cls = 3, icon = -1, low = 0;
    CtBattleStatusScanEx(s, cmb, &cls, &icon, &low);
    s[BR_STATUS_POSE_CLASS] = (uint8_t)cls; s[BR_STATUS_ICON_STATE + cmb] = low ? 0x80 : (icon < 0) ? 0xFF : (uint8_t)icon;
    return cls;
  }
  s[0x84] = s[BR_EQUIP_STOLEN + cmb] ? 0x00 : 0x03;                        // 2F99-2FA4
  s[BR_STATUS_ICON_STATE + cmb] = 0xFF;                                         // 2FA6-2FA8
  int b = CtRomByte(gRom, 0x400000L, (long)(ROM_COMBATANT_X128 + cmb * 2)) | (CtRomByte(gRom, 0x400000L, (long)(ROM_COMBATANT_X128 + 1 + cmb * 2)) << 8);
  s[0xA2] = (uint8_t)b; s[0xA3] = (uint8_t)(b >> 8);              // 2FAB-2FB6 LDA CC:F8ED,X / TAY / STY $A2
  s[0x80] = 0; s[0x81] = 0;                                       // 2FB8 TDC / STA $80 (sixteen bits)
  if (s[BR_PC_DOOMED + cmb] || (s[(BR_COMBATANT_STATUS + b) & 0xFFFF] & 0x80)) {     // 2FBD-2FC7
    s[BR_TARGET_DELISTED + cmb] = 1; s[BR_PC_WINDOW_CURSOR + cmb] = 0xFF;                  // 2FC9-2FD0
  }
  for (uint32_t r = ROM_STATUS_SCAN_TBL; (long)(r + 4) <= gRomLen; r += 4) {   // 2FD3 TDC / TAX ... 3026 INX x4
    int off = CtRomByte(gRom, 0x400000L, (long)(r));
    if (off & 0x80) {                                             // 2FD9 BMI -> 302C
      if ((s[(BR_COMBATANT_FLAGS + b) & 0xFFFF] & 0x01) && !s[BR_EQUIP_STOLEN + cmb]) {   // 302C-303A
        s[BR_STATUS_ICON_STATE + cmb] = 0x80;                                   // 303C-303E
        if (s[BR_STATUS_ICON_LATCH + cmb] != 0x12 && cmb < 3) s[BR_PC_WINDOW_CURSOR + cmb] = 0xFF;   // 3041-304F
        s[BR_STATUS_POSE_CLASS] = 0x12;                                         // 3052-3058
        return 0x12;
      }
      break;                                                      // -> 3056
    }
    if (!(s[(BR_COMBATANT_STATUS + b + off) & 0xFFFF] & CtRomByte(gRom, 0x400000L, (long)(r + 1)))) {   // 2FDB-2FEA
      if (r != ROM_STATUS_SCAN_TBL || !s[BR_PC_DOOMED + cmb]) continue; // 2FEC-2FFC: record 0 holds for a doomed one too
    }
    int cl = CtRomByte(gRom, 0x400000L, (long)(r + 3));           // 2FFE LDA $CCF782,X
    if (cl == 0xFF) { if (s[BR_CMD_VETO_FLAGS]) continue; cl = 0x03; }       // 3002-300B
    s[0x84] = (uint8_t)cl;                                        // 300D
    int ic = CtRomByte(gRom, 0x400000L, (long)(r + 2));           // 3011 LDA $CCF781,X / BMI
    if (!(ic & 0x80)) {
      s[BR_STATUS_ICON_STATE + cmb] = (uint8_t)ic;                              // 3017
      if (ic != s[BR_STATUS_ICON_LATCH + cmb]) s[BR_PC_WINDOW_CURSOR + cmb] = 0xFF;          // 301A-3021
    }
    break;                                                        // 3024 -> 3056
  }
  s[BR_STATUS_POSE_CLASS] = s[0x84];                                            // 3056-3058
  return s[0x84];
}
// C1/30B6: the arm's clears (every handler but C1/3191 opens with it).
// ...and for a seat (C1/30C7 `CPX #0003 / BCS`) it puts the seat's OBJ palette row back: `LDA $993C,X / JSR C1/0111 (x16) /
// TAY / LDX #001A / LDA $2100,Y / STA $2300,Y` -- colours 0-12 from the base page, which undoes the status colour cycle
// (CF/E7D7) whenever the icon state is re-dispatched; the cycle's ramp then starts over.
void battleIconClear(CtBattleHost* h, int cmb) {
  uint8_t* s = h->mem;
  s[0xA483 + cmb] = 0; s[BR_STATUS_ICON_ARMED + cmb] = 0; s[0xA457 + cmb] = 0; s[BR_STATUS_PALCYC_ON + cmb] = 0; s[BR_STATUS_ICON_STATE3 + cmb] = 0;
  if (cmb < 3) {                                                   // C1/30C7-30CA
    int row = (BT_OBJPAL(h, cmb) << 4) & 0xFF;                        // C1/30CC-30D2 ($993C,X)
    for (int i = 0; i < 0x1A; i++) s[BR_CGRAM_LIVE + 0x100 + row + i] = s[BR_CGRAM_BASE + 0x100 + row + i];   // C1/30D3-30DE
  }
}
// C1/3107-313D, the tail of state 3 (berserk): a PC's row in red. 24 bytes of the base page, then CC/F77B-F77E -- 7F 25 56 04 -- over
// colours 3 and 4. Only the live page: C1/30CC, in every other state's clear but 1, 2 and 10's, brings the character's own colours back. The row stays in $80.
static void battleBerserkRow(CtBattleHost* h, int cmb) {
  uint8_t* s = h->mem;
  if (cmb >= 3) return;                                            // C1/3107 CPX #0003 / BCS
  int row = (BT_OBJPAL(h, cmb) << 4) & 0xFF;                        // C1/310C-3112 ($993C,X)
  s[0x80] = (uint8_t)row; s[0x81] = 0;                             // C1/3113 STY $80: the PC walk reads it back (battlePcWalk)
  for (int i = 2; i < 0x1A; i++) s[BR_CGRAM_LIVE + 0x100 + row + i] = s[BR_CGRAM_BASE + 0x100 + row + i];   // C1/3115-3120
  if (!gRom || (long)ROM_BERSERK_COLOURS + 4 > gRomLen) return;
  for (int i = 0; i < 4; i++) s[BR_CGRAM_LIVE + 0x106 + row + i] = CtRomByte(gRom, 0x400000L, (long)(ROM_BERSERK_COLOURS + i));   // C1/3124-313D
}
// C1/308C, per combatant: present ($96F5) and the icon state differs from the latch -> the latch, four clears, and the
// handler at C1/3216[state] (a negative state dispatches as 0; 15 = C1/419C `BRL C1/4BC8`, a no-op here). An arm parks
// the cursor $A4DB,X at FF and the timer $A4BA,X at 1. battle_status_render.md, "Source notes".
void battleIconDispatch(CtBattleHost* h, int cmb) {
  uint8_t* s = h->mem;
  if (!s[BR_PRESENT + cmb]) return;                                // 1308E
  uint8_t st = s[BR_STATUS_ICON_STATE + cmb];
  if (st == s[BR_STATUS_ICON_LATCH + cmb]) return;                           // 13093-13099
  s[BR_STATUS_ICON_LATCH + cmb] = st;                                        // 1309B
  s[BR_STATUS_ICON_ARMED + cmb] = 0; s[BR_STATUS_PALCYC_STEP + cmb] = 0; s[BR_TARGET_DELISTED + cmb] = 0; s[BR_STATUS_PALCYC_ON + cmb] = 0;   // 1309E-130A7
  int state = (st & 0x80) ? 0 : st;                            // 130AA-130B0
  int grp = -1, per = -1;
  switch (state) {
    case 0:  battleIconClear(h, cmb); battleIconTrace(h, cmb, "clear"); return;                       // C1/30B6
    case 6: case 7: case 11: case 12: case 13:
      battleIconClear(h, cmb); s[BR_STATUS_PALCYC_ON + cmb]++; s[BR_STATUS_PALCYC_STEP + cmb] = 0; battleIconTrace(h, cmb, "mark"); return;   // C1/3185
    case 15: battleIconTrace(h, cmb, "state15"); return;                                                // C1/419C
    case 1: case 2: case 10: grp = 0x10; per = 0; break;                                              // C1/3191 (no clear)
    case 3:  battleIconClear(h, cmb); grp = 0x20; per = 1; s[BR_STATUS_ICON_STATE3 + cmb]++; battleBerserkRow(h, cmb); break;   // C1/30E1
    case 4:  battleIconClear(h, cmb); grp = 0x30; per = 2; break;                                     // C1/31B0
    case 5:  battleIconClear(h, cmb); grp = 0x40; per = 3; break;                                     // C1/31D2
    case 8:  battleIconClear(h, cmb); grp = 0x50; per = 4; break;                                     // C1/31F4
    case 9:  battleIconClear(h, cmb); grp = 0x60; per = 5; break;                                     // C1/3163
    case 14: battleIconClear(h, cmb); grp = 0x70; per = 6; break;                                     // C1/3141
    default: return;
  }
  s[BR_STATUS_ICON_ARMED + cmb]++; s[BR_STATUS_PALCYC_STEP + cmb] = 0; s[BR_STATUS_ICON_FRAME + cmb] = 0xFF; s[BR_STATUS_ICON_GROUP + cmb] = (uint8_t)grp; s[BR_STATUS_ICON_TIMER + cmb] = 1;
  s[BR_STATUS_ICON_PERIOD + cmb] = (gRom && (long)(ROM_STATUS_ICON_PERIOD + per) < gRomLen) ? CtRomByte(gRom, 0x400000L, (long)(ROM_STATUS_ICON_PERIOD + per)) : 1;
  battleIconTrace(h, cmb, "arm");
}
// CC/F102, called from C1/409C at every action open, one instruction before `INC $A013` (C1/40A6): $A44C[0..10] := $55
// -- every latch mismatches its state, so the next dispatch re-runs every handler (a live icon restarts at cursor 0).
static void battleIconLatchClobber(CtBattleHost* h) {
  for (int c = 0; c < 11; c++) h->mem[BR_STATUS_ICON_LATCH + c] = 0x55;
}
// C1/4064-409C, the second frame of C1/4058: the CF/FFFD-FFFF bytes (00 00 00), then `LDA $AE94 / AND #40 / TAX / STX
// $A0B3` -- the script loader's choice of mask word (C1/4566, C1/458F, C1/474E) -- then CC/F102. battle_ai_interp.md,
// "Source notes".
void battleOpen409C(CtBattleHost* h) {
  h->mem[BR_SCRIPT_MASK_WORD2] = (uint8_t)(h->mem[BR_ACTION_HDR_FLAGS] & 0x40);              // C1/4093-4099
  battleIconLatchClobber(h);                                       // C1/409C JSL CC/F102
}
// C1/40FB-4114, at every action's close, before C1/4116's wait and the CC/F06B wipe that resets the roles: `LDA $A014,X /
// BMI done / CMP #03 / BCC next / TAY / LDA $1D0C,Y / STA $98AC,Y / LDA $1D23,Y / STA $98B4,Y` -- every enemy role up to the
// list's first negative entry has its mover base ($98AF / $98B7 + slot) put on its live foot, so a segment that was in
// flight when the action began goes on from where the action's script left the enemy.
void battleCloseRebase40FB(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  for (int x = 0; x < 11; x++) {
    int r = s[BR_ACTION_ROLES + x];
    if (r & 0x80) break;                                           // C1/4100 BMI
    if (r < 3 || r >= 11) continue;                                // C1/4102-4104 CMP #03 / BCC
    int slot = r - 3;
    BT_MVBASEX(h, slot) = BT_LIVEX(h, r); BT_MVBASEY(h, slot) = BT_LIVEY(h, r);   // C1/4107-4110
  }
}
// C1/411D-4131, at every action close (after the CC/F06B wipe at C1/4119): `LDA $99D9 / PHA / STZ $99D9 / STZ $A102 /
// loop: JSR C1/305C / LDA $A102 / BEQ loop / PLA / STA $99D9`. C1/305C scans one combatant ($99D9, present only), steps
// the cursor and on the wrap 11 -> 3 raises $A102, then runs C1/308C for all eleven -- so a close scans every
// combatant 0..10 and dispatches after each. This is where a status landed mid-action reaches its icon.
void battleStatusCloseService(CtBattleHost* h) {
  uint8_t* s = h->mem;
  uint8_t saved = s[BR_STATUS_SCAN_CURSOR];
  s[BR_STATUS_SCAN_CURSOR] = 0; s[BR_STATUS_SCAN_WRAPPED] = 0;
  for (int guard = 0; guard < 16 && !s[BR_STATUS_SCAN_WRAPPED]; guard++) {       // C1/305C
    int cmb = s[BR_STATUS_SCAN_CURSOR];
    s[0x94] = (uint8_t)cmb; s[0x95] = 0;                         // 1305F-13060 TAX / STX $94
    if (cmb < 11 && s[BR_PRESENT + cmb]) battleStatusScan2F97(h, cmb);   // 13062-13067 JSR C1/2F97, whole
    s[BR_STATUS_SCAN_CURSOR]++;                                                 // 1306A
    if (s[BR_STATUS_SCAN_CURSOR] == 0x0B) { s[BR_STATUS_SCAN_WRAPPED]++; s[BR_STATUS_SCAN_CURSOR] = 3; }       // 13070-13079
    for (int c = 0; c < 11; c++) battleIconDispatch(h, c);       // 1307C-1308B
  }
  s[BR_STATUS_SCAN_CURSOR] = saved;                                             // 1412F-4131
}
// CF/EDC0 -> CF/EE2C, the OAM build pass, once per combatant per frame: skipped whole while $A013 or $A0FE is set;
// for an armed icon `DEC $A4BA,X / BNE draw / LDA $A4C5,X / STA $A4BA,X / INC $A4DB,X / CMP #04 / BNE / STZ` -- the
// cursor advances every `period` frames and wraps at 4.
void battleIconBuildFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (s[BR_ACTION_ACTIVE] || s[BR_OUTCOME_STAGED]) return;                            // FEDC0-FEDCA
  for (int c = 0; c < 11; c++) {
    if (!s[BR_STATUS_ICON_ARMED + c]) continue;                                // FEE38
    if (--s[BR_STATUS_ICON_TIMER + c] != 0) continue;                          // FEE47
    s[BR_STATUS_ICON_TIMER + c] = s[BR_STATUS_ICON_PERIOD + c];                               // FEE4C
    s[BR_STATUS_ICON_FRAME + c] = (uint8_t)((s[BR_STATUS_ICON_FRAME + c] + 1) & 0xFF);       // FEE52
    if (s[BR_STATUS_ICON_FRAME + c] == 4) s[BR_STATUS_ICON_FRAME + c] = 0;                   // FEE58-FEE5D
    { static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
      if (on) fprintf(stderr, "icontick f%d cmb%d cur=%d per=%d" CT_BATTLE_NL, h->frames, c, s[BR_STATUS_ICON_FRAME + c], s[BR_STATUS_ICON_PERIOD + c]); }
  }
}

// ---- The run-away counter and its two consumers (battle_flee.md) ----
void battleFleeTrace(CtBattleHost* h, const char* ev) {
  // Recorded like battleTrace's events, so a shot can be anchored on a flee moment (CT_BATTLESHOT_ON=ranaway-open+23).
  { size_t n = 0; while (n + 1 < sizeof h->lastEvent && ev[n]) { h->lastEvent[n] = ev[n]; n++; }
    h->lastEvent[n] = 0; h->lastEventFrame = h->frames; h->eventSeq++; }
  if (h->watchEv[0] && !strcmp(ev, h->watchEv)) { h->watchSeen++; h->watchFrame = h->frames; }
  static int on = -1; if (on < 0) { const char* t = getenv("CT_BATTLE_TRACE"); on = (t && *t) ? 1 : 0; }
  if (!on) return;
  const uint8_t* s = h->mem;
  fprintf(stderr, "flee f%d %s ctr=%d cd=%d flags=%02X msg=%02X box=%02X dwell=%d" CT_BATTLE_NL, h->frames, ev,
          s[BR_RUN_HOLD_FRAMES] | (s[BR_RUN_HOLD_FRAMES + 1] << 8), s[BR_FLEE_TRIGGER] | (s[BR_FLEE_TRIGGER + 1] << 8), s[BR_BATTLE_FLAGS], s[BR_MSG_LAST_ID], s[BR_MSG_DRAW_STATE],
          s[BR_MSG_DWELL_ON] ? s[BR_MSG_DWELL_COUNT] : 0);
}
// CF/E706-E73A, the run-away counter of the bank-CF frame service: L and R held (`$4218 & 30`) count $99CF up, and past
// 0x78 in a fleeable fight (`$2989` bit 7 clear) INC $99CD; a release clears $99D1 / $99CF / $99D0. Nothing during an
// action ($A013). battle_flee.md. CT_HOLDBTN ("mask@from:len,..", battle frames) is the headless pad here too.
unsigned battleHoldBtnMask(const CtBattleHost* h) {
  static int parsed = -1; static unsigned mk[32], f0[32], ln[32]; static int n = 0;
  if (parsed < 0) { parsed = 0; const char* q = getenv("CT_HOLDBTN");
    while (q && *q && n < 32) { unsigned a = 0, b = 0, c = 0;
      if (sscanf(q, "%x@%u:%u", &a, &b, &c) == 3) { mk[n] = a; f0[n] = b; ln[n] = c; n++; }
      while (*q && *q != ',') q++;  if (*q == ',') q++; } }
  unsigned m = 0;
  for (int i = 0; i < n; i++) if ((unsigned)h->frames >= f0[i] && (unsigned)h->frames < f0[i] + ln[i]) m |= mk[i];
  return m;
}
// CF/E6D9-E705, the demo battle's button (`$2989` bit 5): any bit of `$4218 | $4219` latches $A097, then $BB00 walks
// down one step a frame and at zero `LDA #80 / STA $BB80 / JML C0:FF00` resets. The pad is the auto-read's
// (h->joyAutoRead; headless, CT_HOLDBTN). `live`: the pass runs. battle_flee.md, "Source notes".
void battleDemoAbortFrame(CtBattleHost* h, int live) {
  uint8_t* s = h->mem;
  if (!(s[BR_BATTLE_FLAGS] & 0x20)) return;                             // FE6D9
  unsigned held = h->joyAutoRead | h->demoMaskPrev;            // FE6E0-FE6E8
  h->demoMaskPrev = battleHoldBtnMask(h);
  if (!live) return;
  if (held) s[BR_DEMO_ABORT_LATCH] = 0x01;                                  // FE6EA
  if (!s[BR_DEMO_ABORT_LATCH]) return;                                      // FE6EF
  s[BR_INIDISP] = (uint8_t)(s[BR_INIDISP] - 1);                        // FE6F4-FE6F8
  if (s[BR_INIDISP]) return;                                       // FE6FB
  s[BR_DEMO_EXIT_MARK] = 0x80;                                            // FE6FD
  h->resetReq = 1;                                             // FE702 JML C0:FF00
}
void battleFleeCounterFrame(CtBattleHost* h, int live) {
  uint8_t* s = h->mem;
  // $4218 is the auto-read joypad, the pad as it stood the frame before: CF/E70B reads the register itself
  // (h->joyAutoRead), raw: the button map ($2993-$299A) does not move the run away. The hold / release trace follows
  // CT_HOLDBTN's mask on its own frame; the count follows the register.
  // battle_flee.md, "Source notes".
  unsigned maskNow = battleHoldBtnMask(h);
  int held = (h->joyAutoRead & 0x0030) == 0x0030 || (h->fleeMaskPrev & 0x30) == 0x30;
  h->fleeMaskPrev = maskNow;
  int padNow = (h->joyAutoRead & 0x0030) == 0x0030 || (maskNow & 0x30) == 0x30;
  if (padNow != h->fleeHeldPrev) { h->fleeHeldPrev = padNow; battleFleeTrace(h, padNow ? "hold" : "release"); }
  if (!live) return;                                           // the pass has not started (see battleDemoAbortFrame)
  if (s[BR_ACTION_ACTIVE]) return;                                       // FE706
  if (held) {
    uint16_t c = (uint16_t)((s[BR_RUN_HOLD_FRAMES] | (s[BR_RUN_HOLD_FRAMES + 1] << 8)) + 1);   // FE715-FE717 (16-bit INC)
    s[BR_RUN_HOLD_FRAMES] = (uint8_t)c; s[BR_RUN_HOLD_FRAMES + 1] = (uint8_t)(c >> 8);
    if (c >= 0x78 && !(s[BR_BATTLE_FLAGS] & 0x80)) {                     // FE71D-FE728
      uint16_t t = (uint16_t)((s[BR_FLEE_TRIGGER] | (s[BR_FLEE_TRIGGER + 1] << 8)) + 1);   // FE72A INC $99CD (16-bit)
      s[BR_FLEE_TRIGGER] = (uint8_t)t; s[BR_FLEE_TRIGGER + 1] = (uint8_t)(t >> 8);
      if (t == 1) battleFleeTrace(h, "threshold");
    }
  } else { s[BR_CANT_FLEE_POSTED] = 0; s[BR_RUN_HOLD_FRAMES] = 0; s[BR_RUN_HOLD_FRAMES + 1] = 0; }      // FE732-FE738
}
// ---- The selection bracket's clocks (battle_bracket.md). Both run in the same bank-CF frame-service pass, from the
// band's arm frame on (CD/0512). ----
// CF/E73B-E745, right after the run-away counter: `INC $9931 / LDA $9931 / AND #03 / BNE / INC $993A` -- a request
// to rebuild the menu's sprites every fourth frame (CC/F0E6 restarts the count at every action).
void battleRebuildReqFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  s[BR_MENU_PASS_PHASE]++;                                                 // FE73B
  if (!(s[BR_MENU_PASS_PHASE] & 3)) s[BR_MENU_PASS_REQ]++;                           // FE73E-FE745
}
// CF/E5AA-E5DB: `INC $A4EF`, back to 0 at 3E, then colour 14 of OBJ palette 1 ($233C) -- of palette 5 ($23BC) when
// bit 3 of `$9F46` (EOR 08 while $A101 is set) is -- := D1:5980[$A4EF*2], the 62-step grey triangle. The NMI has
// uploaded the page before this runs, so the picture shows the previous step.
// CF/E602: the palette rotation op 6B arms (`$AB4E` on, every `$AB4B` frames): OBJ palette 4's colours 1..12 ($2382..$2398)
// rotate up by one (new C1 = old C12); with `$A08B` set also the arena's rows from `$99D3`
// (battle_asc_ops_orbit_shake_offsets.md sec. 4).
void battleFxPalRotateFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!s[BR_PAL_ROTATE_ON]) return;
  if (--s[BR_PAL_ROTATE_COUNT]) return;
  s[BR_PAL_ROTATE_COUNT] = s[BR_PAL_ROTATE_PERIOD];
  { uint8_t lo = s[BR_CGRAM_LIVE + 0x198], hi = s[BR_CGRAM_LIVE + 0x199];                          // colour 12 -> colour 1, the rest up by one
    for (int a = 0x2398; a > 0x2382; a -= 2) { s[a] = s[a - 2]; s[a + 1] = s[a - 1]; }
    s[BR_CGRAM_LIVE + 0x182] = lo; s[BR_CGRAM_LIVE + 0x183] = hi; }
  if (s[BR_ARENA_ROTATE_ON]) {                                                   // the arena's rows ($99D3): not reached by GATO's fight
    int lo = s[BR_ARENA_CGRAM_FIRST] & 0x0F, first = s[BR_ARENA_CGRAM_FIRST], last = s[BR_ARENA_CGRAM_FIRST] | 0x0F;
    (void)lo;
    { int a0 = 0x2200 + 2 * first, a1 = 0x2200 + 2 * last; uint8_t l = s[a1], h8 = s[a1 + 1];
      for (int a = a1; a > a0; a -= 2) { s[a] = s[a - 2]; s[a + 1] = s[a - 1]; }
      s[a0] = l; s[a0 + 1] = h8; }
    for (int row = ((last + 0x10) & 0xF0); row < 0x80; row += 0x10) {
      int a0 = 0x2200 + 2 * (row + 1), a1 = 0x2200 + 2 * (row + 15); uint8_t l = s[a1], h8 = s[a1 + 1];
      for (int a = a1; a > a0; a -= 2) { s[a] = s[a - 2]; s[a + 1] = s[a - 1]; }
      s[a0] = l; s[a0 + 1] = h8;
    }
  }
}
// CF/E7D7 (CF/E5A7): the status colour cycle of the three seats. While $A46D,Y (C1/3185's mark) and not $A101, colours 1
// and 12 of the seat's OBJ palette row ($993C,Y << 4) take CE/0100[CC/F754[state] + $A499,Y], $A499,Y += 2 a frame,
// wrapping at 7C. battle_status_render.md, "Source notes".
#define ROM_STATUS_PALCYC_BASE 0x0CF754u   /* CC/F754[state]: the state's ramp offset into CE/0100 */
#define ROM_STATUS_PALCYC_RAMP 0x0E0100u   /* CE/0100: the ramps, BGR555 words */
static void battleStatusPalCycle(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int y = 2; y >= 0; y--) {                                   // FE7D7-FE7DE / FE833-FE835
    if (!s[BR_STATUS_PALCYC_ON + y] || s[BR_OBJ_PALETTE_FLIPPED]) continue;                     // FE7E0-FE7E8
    int st = (s[BR_STATUS_ICON_STATE + y] << 1) & 0xFF;                          // FE7EC-FE7F0 LDA / ASL (8-bit) / TAX
    int x = ((CtRomByte(rom, 0x400000L, (long)(ROM_STATUS_PALCYC_BASE + st)) | (CtRomByte(rom, 0x400000L, (long)(ROM_STATUS_PALCYC_BASE + st + 1)) << 8)) + s[BR_STATUS_PALCYC_STEP + y]) & 0xFFFF;   // FE7F1-FE7FB
    uint8_t pal = BT_OBJPAL(h, y);                                    // $993C,Y
    if (pal == 0x08) continue;                                     // FE7FF-FE804
    int row = (pal << 4) & 0xFF;                                   // FE806-FE80A
    if ((long)ROM_STATUS_PALCYC_RAMP + x + 1 >= rl) continue;
    s[BR_CGRAM_LIVE + 0x102 + row] = s[BR_CGRAM_LIVE + 0x118 + row] = CtRomByte(rom, 0x400000L, (long)(ROM_STATUS_PALCYC_RAMP + x));       // FE80B-FE812
    s[BR_CGRAM_LIVE + 0x103 + row] = s[BR_CGRAM_LIVE + 0x119 + row] = CtRomByte(rom, 0x400000L, (long)(ROM_STATUS_PALCYC_RAMP + x + 1));   // FE815-FE81C
    s[BR_STATUS_PALCYC_STEP + y] = (uint8_t)(s[BR_STATUS_PALCYC_STEP + y] + 2);                  // FE821-FE824
    if (s[BR_STATUS_PALCYC_STEP + y] == 0x7C) s[BR_STATUS_PALCYC_STEP + y] = 0;                  // FE827-FE82E
  }
}
void battlePulseFrame(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  // CF/E58A-E599, the service's head: `DEC $A112 / BNE / LDA #0C / STA $A112 / LDA $A110 / EOR #01 / STA $A110` -- the
  // low-HP blink the strip's routines read (C1/0299 / C1/05A7: a seat at or under max HP / 8 takes attribute 2D while it
  // is up), every 12 frames from the boot's 08 (CC/E378).
  if (--s[BR_HUD_BLINK_COUNT] == 0) { s[BR_HUD_BLINK_COUNT] = 0x0C; s[BR_HUD_BLINK_PHASE] ^= 0x01; }
  battleStatusPalCycle(h);                                     // FE5A7 JSR CF/E7D7, the instruction before
  uint8_t a = (uint8_t)(s[BR_BRACKET_PULSE_STEP] + 1);                       // FE5AA-FE5B0
  if (a == 0x3E) a = 0;                                        // FE5B2-FE5B5
  s[BR_BRACKET_PULSE_STEP] = a;
  if (!rom || (long)ROM_BRACKET_PULSE_TBL + 2 * 0x3E > rl) return;
  int m = s[BR_OBJ_PALETTE_FLIPPED] ? (s[BR_OAM_PALETTE_BITS] ^ 0x08) : s[BR_OAM_PALETTE_BITS];          // FE5BA-FE5C6
  int dst = (m & 0x08) ? 0x23BC : 0x233C;                      // FE5C9-FE5CB
  s[dst] = CtRomByte(rom, 0x400000L, (long)(ROM_BRACKET_PULSE_TBL + a * 2));                 // FE5CD-FE5D8 / FE5DD-FE5E8
  s[dst + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_BRACKET_PULSE_TBL + a * 2 + 1));
}
// C1/1115: OAM entries 0-3 = CC:F604[k] = [dx, dy, name, attribute] at the chooser's foot $1D0C/$1D23,$95D5, attribute
// (CC:F607[k] & F1) | $9F46, $0900 = AA. C1/17DD then decides what entries 0-3 carry (C1/1AFE, C1/1979, C1/180F,
// C1/18B0). battle_bracket.md.
#define ROM_BRACKET_OAM_TBL 0x0CF604u     /* CC:F604: 4 x [dx, dy, name, attribute] */
// C1/1115 itself, no gate (its callers' gates are CtBattleBracketBuild's and battleMenuPass's): 0 when nothing is placed.
int battleBracketPlace(const CtBattleHost* h, const uint8_t* w, CtBattleOamEntry out[4]) {
  if (!w || !gRom || (long)ROM_BRACKET_OAM_TBL + 16 > gRomLen) return 0;
  int seat = w[BR_CURRENT_CHOOSER];
  if (seat >= 11) return 0;
  int fx = (h && h->mvInited) ? BT_LIVEX(h, seat) & 0xFF : w[BR_FOOT_X + seat];
  int fy = (h && h->mvInited) ? BT_LIVEY(h, seat) & 0xFF : w[BR_FOOT_Y + seat];
  for (int k = 0; k < 4; k++) {                                // C1/111B-1148
    const uint8_t* e = CtRomPtr(gRom, gRomLen, ROM_BRACKET_OAM_TBL + (long)k * 4, 4);
    out[k].x = (uint8_t)(e[0] + fx);
    out[k].y = (uint8_t)(e[1] + fy);
    out[k].name = e[2];
    out[k].attr = (uint8_t)((e[3] & 0xF1) | w[BR_OAM_PALETTE_BITS]);
  }
  return 1;
}
int CtBattleBracketBuild(const CtBattleHost* h, const uint8_t* w, CtBattleOamEntry out[4]) {
  if (!w || (w[BR_CURRENT_CHOOSER] & 0x80)) return 0;                      // C1/1157 BPL / C1/17E0 -> C1/1AFE
  if (w[BR_TARGET_SELECT_OPEN]) return 0;                                     // C1/1164 -> C1/1561 / C1/17E8 -> C1/1979
  if (!battleBracketPlace(h, w, out)) return 0;
  if (w[BR_MENU_SUBMODE] == 1 && w[BR_TECH_CURSOR_REC] >= 0x39 && w[BR_TECH_CURSOR_REC + 4] != 0xFF) return 0;   // C1/17FE-180F: the partners' hands
  return 1;
}


#define BS_R(s, a)    ((s)[(unsigned)(a) & 0xFFFFu])
#define BS_R16(s, a)  (BS_R(s, a) | (BS_R(s, (a) + 1) << 8))

int bsRom8(long a) { long rl = 0; const uint8_t* r = CtBattleRom(&rl); return (r && a >= 0 && a < rl) ? CtRomByte(r, rl, a) : 0; }
int bsRom16(long a) { return bsRom8(a) | (bsRom8(a + 1) << 8); }
static uint8_t bsX12(uint8_t a) { uint8_t a4 = (uint8_t)(a << 2); return (uint8_t)((uint8_t)(a4 << 1) + a4); }   // `ASL / ASL / STA $80 / ASL / CLC / ADC $80` (8-bit)

// CF/FD02 ($0CC0) / CF/FD36 ($A6E1) / CF/FD6A ($0E80): the post -- `TDC / TAX`, the record's slot 0 (DMAP 01, BBAD 18, the
// source, $0180 bytes, VRAM $7820), then `LDA #80 / STA $A0`. The last post before the NMI wins (one slot).
void bsPost(uint8_t* s, int src) {
  s[BR_TEXT_POST_DMAP] = 0x01; s[BR_TEXT_POST_BBAD] = 0x18;
  s[BR_TEXT_POST_SRC_LO] = (uint8_t)src; s[BR_TEXT_POST_SRC_HI] = (uint8_t)(src >> 8); s[BR_TEXT_POST_SRC_BANK] = (src == 0xA6E1) ? 0x7E : 0x00;
  s[BR_TEXT_POST_SIZE_LO] = 0x80; s[BR_TEXT_POST_SIZE_HI] = 0x01; s[BR_TEXT_POST_VRAM_LO] = 0x20; s[BR_TEXT_POST_VRAM_HI] = 0x78;
  s[BR_STRIP_TEXT_POST_REQ] = 0x80;
}
// C1/011F: the three digits of the 16-bit $9499 -- `SBC #0064 / STA` until the borrow, the last one added back (stored),
// the same with #000A (the last add not stored) -- as CC/F903 tiles: $949D hundreds, $949E tens, $949F ones; $949C := FF.
static void bsDigits3(uint8_t* s) {
  unsigned v = BS_R16(s, BR_DIGIT_VALUE); int hu = 0, te = 0;
  for (;;) { int nb = v >= 100; v = (v - 100) & 0xFFFF; hu++; if (!nb) break; }   // C1/0122-012D
  v = (v + 100) & 0xFFFF; hu--;                                                    // C1/012F-0139
  for (;;) { int nb = v >= 10; v = (v - 10) & 0xFFFF; te++; if (!nb) break; }     // C1/013D-0148
  int on = (int)((v + 10) & 0xFFFF); te--;                                         // C1/014A-0151
  BS_W(s, BR_DIGIT_VALUE, v); BS_W(s, BR_DIGIT_VALUE + 1, v >> 8);
  BS_W(s, BR_DIGIT_ONES, bsRom8(ROM_HUD_DIGIT_TILES + on));                                 // C1/0153-016F
  BS_W(s, BR_DIGIT_TENS, bsRom8(ROM_HUD_DIGIT_TILES + te));
  BS_W(s, BR_DIGIT_HUNDREDS, bsRom8(ROM_HUD_DIGIT_TILES + hu));
  BS_W(s, BR_DIGIT_THOUSANDS, 0xFF);
}
// C1/0174: the two digits -- $949E tens, $949F ones; $949D = $949C = FF.
static void bsDigits2(uint8_t* s) {
  unsigned v = BS_R16(s, BR_DIGIT_VALUE); int te = 0;
  for (;;) { int nb = v >= 10; v = (v - 10) & 0xFFFF; te++; if (!nb) break; }     // C1/0177-0182
  int on = (int)((v + 10) & 0xFFFF); te--;                                         // C1/0184-018B
  BS_W(s, BR_DIGIT_VALUE, v); BS_W(s, BR_DIGIT_VALUE + 1, v >> 8);
  BS_W(s, BR_DIGIT_ONES, bsRom8(ROM_HUD_DIGIT_TILES + on));                                 // C1/018D-01A4
  BS_W(s, BR_DIGIT_TENS, bsRom8(ROM_HUD_DIGIT_TILES + te));
  BS_W(s, BR_DIGIT_HUNDREDS, 0xFF); BS_W(s, BR_DIGIT_THOUSANDS, 0xFF);
}
static void bsBlankZeros(uint8_t* s) {                               // C1/104E: a leading '0' (tile 73) becomes FF
  if (BS_R(s, BR_DIGIT_HUNDREDS) == 0x73) BS_W(s, BR_DIGIT_HUNDREDS, 0xFF);
  if (BS_R(s, BR_DIGIT_TENS) == 0x73 && BS_R(s, BR_DIGIT_HUNDREDS) == 0xFF) BS_W(s, BR_DIGIT_TENS, 0xFF);
}
static void bsSetWord(uint8_t* s, int at, unsigned v) { BS_W(s, at, v); BS_W(s, at + 1, v >> 8); }
static void bsSetNumber(uint8_t* s, unsigned v) { bsSetWord(s, BR_DIGIT_VALUE, v); }
// C1/034E-037B / C1/05FB-0628: `$A2 := CC/F8ED[seat*2]` (the seat's block), `$9499 := curHP`, and the grey `$A10F`: 1 for
// a fallen seat, and while the blink `$A110` (16-bit) is up for one at or under maxHP / 8 (`LSR` x3, `CMP` / `BEQ` / `BCC`).
static int bsSeatHp(uint8_t* s, int seat) {
  int blk = bsRom16(ROM_COMBATANT_X128 + ((seat << 1) & 0xFFFF));
  bsSetWord(s, BR_SEAT_BLOCK_OFS, (unsigned)blk);
  BS_W(s, BR_HP_GREY, 0);
  unsigned hp = BS_R16(s, BR_CUR_HP + blk);
  bsSetNumber(s, hp);
  if (!hp) BS_W(s, BR_HP_GREY, 1);
  else if ((BS_R16(s, BR_MAX_HP + blk) >> 3) >= hp && BS_R16(s, BR_HUD_BLINK_PHASE)) BS_W(s, BR_HP_GREY, 1);
  return blk;
}
static uint8_t bsHpAttr(const uint8_t* s) { return BS_R(s, BR_HP_GREY) ? 0x2D : 0x29; }   // `LDX #0029 / LDA $A10F / BEQ / LDX #002D`
// C1/06F0: seat $80's ATB gauge -- Y = CC/FA35[seat] + $1A; the fill 0x20 - ((timer << 8) / max >> 3) (C1/00D7: the
// hardware divide, $4204 / $4206; by zero the quotient is FFFF), its eighths: four cells 67, attribute 29 when the timer
// $99DD is out (ready) else 2D, `$83` full cells 6F, then the partial cell 67 + the rest.
static void bsAtbBar(uint8_t* s, int seat) {
  int Y = (bsRom16(ROM_HUD_HP_POS_LAYOUT1 + seat * 2) + 0x1A) & 0xFFFF;
  unsigned t = BS_R(s, BR_ATB_GAUGE_TIMER + seat), m = BS_R(s, BR_ATB_BAR_MAX + seat);
  unsigned num = (t << 8) & 0xFFFF, q = m ? num / m : 0xFFFF;         // C1/0703-071D
  q = (q >> 3) & 0xFFFF;                                              // C1/0720-0727
  uint8_t r82 = (uint8_t)(0x20 - (q & 0xFF)), r83 = (uint8_t)(r82 >> 3);   // C1/072C-0736
  r82 = (uint8_t)(r82 - (uint8_t)(r83 << 3));                         // C1/0738-0742
  for (int i = 0; i < 4; i++) BS_W(s, BR_STRIP_TEXT + Y + 2 * i, 0x67);      // C1/0744-074F
  uint8_t at = BS_R(s, BR_ATB_GAUGE_TIMER + seat) ? 0x2D : 0x29;                  // C1/0752-075D
  for (int i = 0; i < 4; i++) BS_W(s, BR_STRIP_TEXT + 1 + Y + 2 * i, at);        // C1/075F-0768
  for (; r83; r83--, Y += 2) BS_W(s, BR_STRIP_TEXT + Y, 0x6F);              // C1/076B-0778
  if (r82) BS_W(s, BR_STRIP_TEXT + Y, (uint8_t)(r82 + 0x67));              // C1/077A-0781
}
static void bsAllBars(uint8_t* s) {                                  // C1/06D4-06EF: every present seat's gauge
  if (!s[BR_HUD_LAYOUT]) return;
  for (int seat = 0; seat < 3; seat++) if (s[BR_PRESENT + seat]) bsAtbBar(s, seat);
}
// C1/08E8 (A = a seat): its name lit -- 29 over the attributes of five cells on two rows at CC/FA29[seat] (CC/FA23 in layout 1).
static void bsNameLit(uint8_t* s, uint8_t seat) {
  int X = (seat << 1) & 0xFF;                                         // `ASL A / TAX`
  int lay = BS_R16(s, BR_HUD_LAYOUT);                                        // `REP #20 / LDA $9F20`
  int Y = bsRom16((lay == 1 ? ROM_HUD_NAME_POS_LAYOUT1 : ROM_HUD_NAME_POS) + X);
  for (int i = 0; i < 10; i += 2) { BS_W(s, BR_STRIP_TEXT + Y + i, 0x29); BS_W(s, BR_STRIP_TEXT + 0x40 + Y + i, 0x29); }
}
// C1/0872: the command hand -- the chooser's columns 6s, 6s+1 cleared on rows 1..6 (8-bit STZ: the tile bytes), and with
// `$A43F` the hand 60 61 / 62 63 at CC/FADD[the head seat's `$95DC`] + 12 x `$A6DD`, unless a target is being picked.
static void bsCmdHand(uint8_t* s) {
  static const int rowA[6] = { 0x0CC0, 0x0D00, 0x0D40, 0x0D80, 0x0DC0, 0x0E00 };
  int X = bsX12(s[BR_CURRENT_CHOOSER]);                                           // C1/0872-087D
  for (int r = 0; r < 6; r++) BS_W(s, rowA[r] + X, 0);                // C1/087E-088D
  for (int r = 0; r < 6; r++) BS_W(s, rowA[r] + 2 + X, 0);            // C1/0890-089F
  if (s[BR_CMD_HAND_REDRAW_REQ]) {                                                    // C1/08A2
    int hd = s[BR_READY_QUEUE_HEAD], Y = bsX12((uint8_t)hd);                       // C1/08A7-08B4
    int row = BS_R(s, BR_CMD_CURSOR + BS_R(s, BR_READY_QUEUE + hd));                 // C1/08B6-08BA
    X = (bsRom16(ROM_COMMAND_HAND_POS + ((row << 1) & 0xFF)) + Y) & 0xFFFF;   // C1/08BD-08C7
    if (!s[BR_TARGET_SELECT_OPEN]) {                                                 // C1/08CB
      BS_W(s, BR_STRIP_TEXT + X, 0x60); BS_W(s, BR_STRIP_TEXT + 2 + X, 0x61);           // C1/08D0-08E1
      BS_W(s, BR_STRIP_TEXT + 0x40 + X, 0x62); BS_W(s, BR_STRIP_TEXT + 0x42 + X, 0x63);
    }
  }
  s[BR_CMD_HAND_REDRAW_REQ] = 0;                                                      // C1/08E4
}
// C1/0785 (A = a seat): its command window, 7 cells x 6 rows of CC/FA41 at text column 6 x seat, attribute 29 -- the Combo
// variant CC/FA6B (Comb in place of Tech) when more than one is queued, the seat has a dual or a triple ($9F25 / $9F28),
// and either the Magus switch is off ($A117 = 0), all three are queued, or the Magus seat $A115 is another seat not queued.
static void bsCmdWindow(uint8_t* s, uint8_t a) {
  int X = bsX12(a), combo = 0;                                        // C1/0785-0790
  if (s[BR_READY_QUEUE_OTHERS] && (BS_R(s, BR_SEAT_HAS_DOUBLE + a) | BS_R(s, BR_SEAT_HAS_TRIPLE + a))) {     // C1/0792-07A0
    if (!s[BR_MAGUS_IN_PARTY] || s[BR_READY_QUEUE_COUNT] == 3) combo = 1;                      // C1/07A2-07AC
    else if (a != s[BR_MAGUS_SEAT] && (BS_R(s, BR_READY_QUEUE + BS_R16(s, BR_MAGUS_SEAT)) & 0x80)) combo = 1;   // C1/07AE-07BB
  }
  long tb = combo ? ROM_COMMAND_WINDOW_COMBO : ROM_COMMAND_WINDOW;
  for (int r = 0, k = 0; r < 6; r++)                                  // C1/07BD-07EC / C1/07EE-081B
    for (int c = 0; c < 7; c++, k++) {
      BS_W(s, BR_STRIP_TEXT + X + r * 0x40 + 2 * c, bsRom8(tb + k)); BS_W(s, BR_STRIP_TEXT + 1 + X + r * 0x40 + 2 * c, 0x29);
    }
}
// C1/081E: the enqueued seats' frames (C1/0929 over the base), the head seat's name lit (C1/08E8), `INC $A43F`, and on
// into the hand C1/0872.
static void bsCmdFrames(uint8_t* s) {
  if (!(s[BR_READY_QUEUE] & 0x80)) battleHudChromeWindow(s, 0x00, 0);        // C1/0820-082A
  if (!(s[BR_READY_QUEUE + 1] & 0x80)) {                                          // C1/082D-0848
    if (!(s[BR_READY_QUEUE] & 0x80)) battleHudChromeWindow(s, 0x0E, 1); else battleHudChromeWindow(s, 0x0C, 0);
  }
  if (!(s[BR_READY_QUEUE + 2] & 0x80)) {                                          // C1/084A-0862
    if (!(s[BR_READY_QUEUE + 1] & 0x80)) battleHudChromeWindow(s, 0x1A, 1); else battleHudChromeWindow(s, 0x18, 0);
  }
  bsNameLit(s, BS_R(s, BR_READY_QUEUE + s[BR_READY_QUEUE_HEAD]));                          // C1/0865-086C
  s[BR_CMD_HAND_REDRAW_REQ]++;                                                        // C1/086F
  bsCmdHand(s);
}
// C1/0560 (reached with `$A6DE != 0`, `$A86B == 0`, `$95DB == 0`): `$95F1 := $A6DE - 1`, the chooser `$95D5 := $A6D9,$A6DD`
// -- the first queued slot when the cursor's is empty (C1/057A-0586, `$A6DD` moved with it) -- each queued seat's window
// (C1/0785), then C1/081E.
static void bsCmdLayer(uint8_t* s) {
  s[BR_READY_QUEUE_OTHERS] = (uint8_t)(s[BR_READY_QUEUE_COUNT] - 1);                               // C1/056A-056E
  int X = s[BR_READY_QUEUE_HEAD]; uint8_t a = BS_R(s, BR_READY_QUEUE + X);                 // C1/0571-0575
  if (a & 0x80) {
    for (X = 0; X < 0x100 && (BS_R(s, BR_READY_QUEUE + X) & 0x80); X++) {}   // C1/057A-0582
    a = BS_R(s, BR_READY_QUEUE + X); s[BR_READY_QUEUE_HEAD] = (uint8_t)X;                  // C1/0584-0589
  }
  s[BR_CURRENT_CHOOSER] = a;                                                      // C1/058A
  for (int k = 0; k < 3; k++) if (!(s[BR_READY_QUEUE + k] & 0x80)) bsCmdWindow(s, s[BR_READY_QUEUE + k]);   // C1/058D-05A1
  bsCmdFrames(s);                                                     // C1/05A3
}
// C1/0299, the rebuild of the command level: rows 1..6 cleared to 2900, the HP / MP headers (layout `$9F20`), every present
// seat's row -- its name in two rows from `$9412` (attribute 2D), HP (C1/011F), ':' (5F; E0 and the max HP in layout 0), MP
// (C1/0174), the gauge's ends 5D / 5E and the gauge (C1/06F0) -- then the enemy names (C1/04DC: `$ACBC` + 24k, 11 codes
// and the row above from +12, rows packed from 2 for every `$98CC` slot in use), then C1/0547-0564 and C1/0560.
void bsRebuild(uint8_t* s) {
  for (int i = 0; i < 0xC0; i++) { s[BR_STRIP_TEXT + 2 * i] = 0x00; s[BR_STRIP_TEXT + 1 + 2 * i] = 0x29; }   // C1/0299-02AB
  int lay = s[BR_HUD_LAYOUT];
  if (lay == 0)      { s[BR_STRIP_TEXT + 0x28] = 0x64; s[BR_STRIP_TEXT + 0x2A] = 0x66; s[BR_STRIP_TEXT + 0x3C] = 0x66; s[BR_STRIP_TEXT + 0x3A] = 0x65; }   // C1/02AD-02C4
  else if (lay == 1) { s[BR_STRIP_TEXT + 0x1A] = 0x64; s[BR_STRIP_TEXT + 0x1C] = 0x66; s[BR_STRIP_TEXT + 0x24] = 0x66; s[BR_STRIP_TEXT + 0x22] = 0x65; }   // C1/02C6-02DB
  else               { s[BR_STRIP_TEXT + 0x26] = 0x64; s[BR_STRIP_TEXT + 0x28] = 0x66; s[BR_STRIP_TEXT + 0x30] = 0x66; s[BR_STRIP_TEXT + 0x2E] = 0x65; }   // C1/02DD-02EC
  int b84 = (lay == 1) ? 0x68 : 0x5A;                                 // C1/02EF-02FF
  for (int seat = 0; seat < 3; seat++, b84 += 0x80) {                 // C1/0305-04D9
    if (!s[BR_PRESENT + seat]) continue;                                  // C1/0309-030E
    int X = bsRom8(ROM_SEAT_X10 + seat), Y = b84;                // C1/0311-0315
    for (int i = 0; i < 5; i++, X++, Y += 2) { BS_W(s, BR_STRIP_TEXT + Y, BS_R(s, BR_SEAT_NAME_ROWS + X)); BS_W(s, BR_STRIP_TEXT + 1 + Y, 0x2D); }
    Y = (b84 - 0x40) & 0xFFFF;                                        // C1/032C-0334
    for (int i = 0; i < 5; i++, X++, Y += 2) { BS_W(s, BR_STRIP_TEXT + Y, BS_R(s, BR_SEAT_NAME_ROWS + X)); BS_W(s, BR_STRIP_TEXT + 1 + Y, 0x2D); }
    int blk = bsSeatHp(s, seat);                                      // C1/034E-037B
    Y = (b84 + (lay == 0 ? 0x0E : lay == 1 ? -0x0E : 0x0C)) & 0xFFFF; // C1/037B-0399
    bsDigits3(s); bsBlankZeros(s);                                    // C1/039A-039D
    BS_W(s, BR_STRIP_TEXT + Y, BS_R(s, BR_DIGIT_HUNDREDS)); BS_W(s, BR_STRIP_TEXT + 2 + Y, BS_R(s, BR_DIGIT_TENS)); BS_W(s, BR_STRIP_TEXT + 4 + Y, BS_R(s, BR_DIGIT_ONES));
    { uint8_t at = bsHpAttr(s);                                       // C1/03B2-03C7
      BS_W(s, BR_STRIP_TEXT + 1 + Y, at); BS_W(s, BR_STRIP_TEXT + 3 + Y, at); BS_W(s, BR_STRIP_TEXT + 5 + Y, at); BS_W(s, BR_STRIP_TEXT + 7 + Y, at); }
    if (lay == 0) {
      BS_W(s, BR_STRIP_TEXT + 6 + Y, 0xE0);                                      // C1/03CF-03D4
      bsSetNumber(s, BS_R16(s, BR_MAX_HP + blk));                          // C1/03DD-03E4 the max HP
      Y = (b84 + 0x16) & 0xFFFF; bsDigits3(s); bsBlankZeros(s);       // C1/03E7-03F1
      BS_W(s, BR_STRIP_TEXT + Y, BS_R(s, BR_DIGIT_HUNDREDS)); BS_W(s, BR_STRIP_TEXT + 2 + Y, BS_R(s, BR_DIGIT_TENS)); BS_W(s, BR_STRIP_TEXT + 4 + Y, BS_R(s, BR_DIGIT_ONES));
      uint8_t at = bsHpAttr(s);                                       // C1/0406-041A
      BS_W(s, BR_STRIP_TEXT + 1 + Y, at); BS_W(s, BR_STRIP_TEXT + 3 + Y, at); BS_W(s, BR_STRIP_TEXT + 5 + Y, at);
    } else BS_W(s, BR_STRIP_TEXT + 6 + Y, 0x5F);                                 // C1/03D6-03D9
    bsSetNumber(s, BS_R16(s, BR_CUR_MP + blk));                            // C1/041B-0422 the MP
    Y = (b84 + (lay == 0 ? 0x1E : lay == 1 ? -6 : 0x14)) & 0xFFFF;    // C1/0425-0443
    bsDigits2(s); bsBlankZeros(s);                                    // C1/0444-0451
    { uint8_t at = bsHpAttr(s);
      if (lay) { BS_W(s, BR_STRIP_TEXT + Y, BS_R(s, BR_DIGIT_TENS)); BS_W(s, BR_STRIP_TEXT + 2 + Y, BS_R(s, BR_DIGIT_ONES));   // C1/0454-0470
                 BS_W(s, BR_STRIP_TEXT + 1 + Y, at); BS_W(s, BR_STRIP_TEXT + 3 + Y, at); }
      else     { BS_W(s, BR_STRIP_TEXT + 2 + Y, BS_R(s, BR_DIGIT_TENS)); BS_W(s, BR_STRIP_TEXT + 4 + Y, BS_R(s, BR_DIGIT_ONES));   // C1/0474-048F
                 BS_W(s, BR_STRIP_TEXT + 3 + Y, at); BS_W(s, BR_STRIP_TEXT + 5 + Y, at); } }
    if (lay) {                                                        // C1/0492-04C3
      Y = (b84 + (lay == 1 ? 0x0A : 0x18)) & 0xFFFF;
      BS_W(s, BR_STRIP_TEXT + Y, 0x5D); BS_W(s, BR_STRIP_TEXT + 0x0A + Y, 0x5E); BS_W(s, BR_STRIP_TEXT + 1 + Y, 0x29); BS_W(s, BR_STRIP_TEXT + 0x0B + Y, 0x29);
      bsAtbBar(s, seat);
    }
  }
  { int b = 0x42;                                                     // C1/04DC-0545: the enemy names
    for (int k = 0; k < 3; k++) {
      if (!s[BR_ENEMY_TYPE_COUNT + k]) continue;                                   // C1/04E5-04EA
      int X = (uint8_t)(k * 24), Y = b;                               // C1/04EC-04F7 (8-bit x24)
      for (int i = 0; i < 11; i++, X++, Y += 2) { BS_W(s, BR_STRIP_TEXT + Y, BS_R(s, BR_ENEMY_NAMES + X)); BS_W(s, BR_STRIP_TEXT + 1 + Y, 0x29); }
      Y = (b - 0x40) & 0xFFFF; X++;                                   // C1/0510-051C
      for (int i = 0; i < 11; i++, X++, Y += 2) { BS_W(s, BR_STRIP_TEXT + Y, BS_R(s, BR_ENEMY_NAMES + X)); BS_W(s, BR_STRIP_TEXT + 1 + Y, 0x29); }
      b += 0x80;                                                      // C1/0533-053A (only for a slot in use)
    } }
  if (!s[BR_READY_QUEUE_COUNT]) return;                                             // C1/0547
  if (s[BR_MENU_SUBMODE_STASH]) {                                                    // C1/054C: a stashed target select
    if (s[BR_TARGET_HIGHLIGHT] == s[BR_TARGET_ROW_DRAWN]) return;                               // C1/0551-0557
    s[BR_READY_HEAD_DRAWN] = 0xFE; bsNameLit(s, s[BR_TARGET_HIGHLIGHT]); return;                // C1/0559-0561 (JMP C1/08E8): the target's row lit
  }
  if (s[BR_MENU_SUBMODE]) return;                                              // C1/0564
  bsCmdLayer(s);                                                      // C1/0560's body
}
// C1/05A7, the one-seat refresh: `$A6E0` rotates 0..2 and that seat (present) gets its HP digits, ':' attribute (and in
// layout 0 the max HP's attributes), MP digits and, in layouts 1/2, every present seat's gauge (C1/06D4). Layout 1 with
// seat 2 queued and `$A09A` = 0 skips to the gauges at once.
static void bsSeatRefresh(uint8_t* s) {
  int lay = s[BR_HUD_LAYOUT];
  if (!(s[BR_READY_QUEUE + 2] & 0x80) && !s[BR_PARTY_WINDOW_SHOWN] && lay == 1) { bsAllBars(s); return; }   // C1/05A7-05B9
  s[BR_HUD_SEAT_ROTATION]++; if (s[BR_HUD_SEAT_ROTATION] >= 3) s[BR_HUD_SEAT_ROTATION] = 0;                     // C1/05BC-05C6
  int seat = s[BR_HUD_SEAT_ROTATION];
  if (!s[BR_PRESENT + seat]) return;                                      // C1/05CF-05D4 -> C1/06EF
  int b86 = bsRom16((lay == 0 ? ROM_HUD_HP_POS_LAYOUT0 : lay == 1 ? ROM_HUD_HP_POS_LAYOUT1 : ROM_HUD_HP_POS_LAYOUT2) + seat * 2);   // C1/05D7-05F6
  int Y = b86, blk = bsSeatHp(s, seat);                               // C1/05FB-0628
  bsDigits3(s); bsBlankZeros(s);                                      // C1/0628-062B
  BS_W(s, BR_STRIP_TEXT + Y, BS_R(s, BR_DIGIT_HUNDREDS)); BS_W(s, BR_STRIP_TEXT + 2 + Y, BS_R(s, BR_DIGIT_TENS)); BS_W(s, BR_STRIP_TEXT + 4 + Y, BS_R(s, BR_DIGIT_ONES));
  uint8_t at = bsHpAttr(s);                                           // C1/0640-0655
  BS_W(s, BR_STRIP_TEXT + 1 + Y, at); BS_W(s, BR_STRIP_TEXT + 3 + Y, at); BS_W(s, BR_STRIP_TEXT + 5 + Y, at); BS_W(s, BR_STRIP_TEXT + 7 + Y, at);
  if (lay == 0) { BS_W(s, BR_STRIP_TEXT + 9 + Y, at); BS_W(s, BR_STRIP_TEXT + 0x0B + Y, at); BS_W(s, BR_STRIP_TEXT + 0x0D + Y, at); }   // C1/0658-0664
  bsSetNumber(s, BS_R16(s, BR_CUR_MP + blk));                              // C1/0667-066E
  Y = (b86 + (lay == 0 ? 0x10 : 0x08)) & 0xFFFF;                      // C1/0671-0685
  bsDigits2(s); bsBlankZeros(s);                                      // C1/0686-0693
  at = bsHpAttr(s);
  if (lay) { BS_W(s, BR_STRIP_TEXT + Y, BS_R(s, BR_DIGIT_TENS)); BS_W(s, BR_STRIP_TEXT + 2 + Y, BS_R(s, BR_DIGIT_ONES));   // C1/0696-06B4
             BS_W(s, BR_STRIP_TEXT + 1 + Y, at); BS_W(s, BR_STRIP_TEXT + 3 + Y, at); }
  else     { BS_W(s, BR_STRIP_TEXT + 2 + Y, BS_R(s, BR_DIGIT_TENS)); BS_W(s, BR_STRIP_TEXT + 4 + Y, BS_R(s, BR_DIGIT_ONES));   // C1/06B6-06D1
             BS_W(s, BR_STRIP_TEXT + 3 + Y, at); BS_W(s, BR_STRIP_TEXT + 5 + Y, at); }
  bsAllBars(s);                                                       // C1/06D4
}
// C1/0EBA: the Tech list's hand cells (columns 1-2 of rows 1..6 of $A6E1) := FF.
static void bsTechHandClear(uint8_t* s) {
  static const int a[12] = { 0xA6E3, 0xA6E5, 0xA723, 0xA725, 0xA763, 0xA765, 0xA7A3, 0xA7A5, 0xA7E3, 0xA7E5, 0xA823, 0xA825 };
  for (int i = 0; i < 12; i++) s[a[i]] = 0xFF;
}
// C1/01A9: a name's codes (the 16 bytes at $94A0, 00-terminated) laid on two rows -- $94A0 the characters, $94B0 the row
// above (FF; 71 over a code 40-68, which becomes +40; 72 over 69-72, which becomes +17).
void bsNameRows(uint8_t* s) {
  memmove(s + BR_NAME_ROWS_SOURCE, s + BR_NAME_BUFFER, 0x10);                              // C1/01A9-01B4 MVN $7E,$7E
  memset(s + BR_NAME_BUFFER, 0xFF, 0x20);                                     // C1/01B7-01BF (A = FFFF after the MVN)
  for (int x = 0; x < 0x10; x++) {                                    // C1/01C5-01F6
    uint8_t c = s[BR_NAME_ROWS_SOURCE + x];
    if (!c) break;
    if (c >= 0x73 || c < 0x40) { s[BR_NAME_BUFFER + x] = c; s[BR_NAME_ROW_ABOVE + x] = 0xFF; }
    else if (c >= 0x69)        { s[BR_NAME_BUFFER + x] = (uint8_t)(c + 0x17); s[BR_NAME_ROW_ABOVE + x] = 0x72; }
    else                       { s[BR_NAME_BUFFER + x] = (uint8_t)(c + 0x40); s[BR_NAME_ROW_ABOVE + x] = 0x71; }
  }
}
// C1/0BD3: three blank cells (FF / 2D) at columns 3..5 of both rows of entry `b82` in $99E3; C1/0C00: four at 17..20.
static void bsEntryCells(uint8_t* s, int b82, int o1, int o2, int n) {
  for (int i = 0; i < n; i++) { BS_W(s, o1 + b82 + 2 * i, 0xFF); BS_W(s, o1 + 1 + b82 + 2 * i, 0x2D); }
  for (int i = 0; i < n; i++) { BS_W(s, o2 + b82 + 2 * i, 0xFF); BS_W(s, o2 + 1 + b82 + 2 * i, 0x2D); }
}
// C1/0B0B: one list entry into $99E3 + `b82` (two rows): an empty entry (FF / FE) or a header (FC "[Double Technique]",
// FD "[Triple Technique]", 18 codes from CC/FB4B) on the lower row from column 3 (C1/0BB6); a tech's name (CC:15C4 + 11 x
// id, C1/01A9) at columns 6..16 of both rows, an FB nothing, between blanks (C1/0BD3, C1/0C00). An upper row a header does
// not write keeps what was there.
static void bsTechEntry(uint8_t* s, int e, int b82) {
  memset(s + BR_NAME_BUFFER, 0xFF, 0x20);                                     // C1/0B0B-0B18
  uint8_t v = s[BR_TECH_LIST + e];
  if (v == 0xFF || v == 0xFE || v == 0xFD || v == 0xFC) {
    if (v == 0xFD || v == 0xFC)                                       // C1/0B3A-0B50
      for (int i = 0; i < 0x12; i++) s[BR_NAME_BUFFER + i] = (uint8_t)bsRom8(ROM_COMBO_TECH_HEADERS + (v == 0xFD ? 0x12 : 0) + i);
    bsEntryCells(s, b82, BR_TECH_LIST_TEXT + 0x46, BR_TECH_LIST_TEXT + 6, 3);                          // C1/0BB6 -> C1/0BD3
    for (int i = 0; i < 0x12; i++) { BS_W(s, BR_TECH_LIST_TEXT + 0x46 + b82 + 2 * i, s[BR_NAME_BUFFER + i]); BS_W(s, BR_TECH_LIST_TEXT + 0x47 + b82 + 2 * i, 0x2D); }   // C1/0BBB-0BD0
    return;
  }
  if (v != 0xFB) {                                                    // C1/0B57-0B7C
    for (int i = 0; i < 11; i++) s[BR_NAME_BUFFER + i] = (uint8_t)bsRom8((long)ROM_TECH_NAMES + v * 11 + i);   // MVN $7E,$CC
    s[BR_NAME_BUFFER + 0xB] = 0;
    bsNameRows(s);
  }
  bsEntryCells(s, b82, BR_TECH_LIST_TEXT + 0x46, BR_TECH_LIST_TEXT + 6, 3);                            // C1/0B81 -> C1/0BD3
  for (int i = 0; i < 11; i++) { BS_W(s, BR_TECH_LIST_TEXT + 0x4C + b82 + 2 * i, s[BR_NAME_BUFFER + i]); BS_W(s, BR_TECH_LIST_TEXT + 0x4D + b82 + 2 * i, 0x2D); }   // C1/0B84-0B99
  for (int i = 0; i < 11; i++) { BS_W(s, BR_TECH_LIST_TEXT + 0x0C + b82 + 2 * i, s[BR_NAME_ROW_ABOVE + i]); BS_W(s, BR_TECH_LIST_TEXT + 0x0D + b82 + 2 * i, 0x2D); }   // C1/0B9B-0BB0
  bsEntryCells(s, b82, BR_TECH_LIST_TEXT + 0x62, BR_TECH_LIST_TEXT + 0x22, 4);                            // C1/0BB2 -> C1/0C00
}
// C1/0A88: the chooser's four list entries from its window top (CC/F38C[seat] + `$95EB,seat`, 8-bit) into $99E3, two rows
// ($80 bytes) each.
void bsTechBuild(uint8_t* s) {
  int seat = s[BR_CURRENT_CHOOSER];
  int e = (uint8_t)(s[BR_TECH_SCROLL + seat] + bsRom8((long)ROM_TECH_LISTBASE + seat));   // C1/0A88-0AA4
  for (int n = 0, b82 = 0; n < 4; n++, b82 += 0x80, e = (e + 1) & 0xFF) bsTechEntry(s, e, b82);   // C1/0AAD-0AD0
}
// C1/0C83-0EB7, the Tech list's image: $99E3 rebuilt (C1/0A88) and copied into $A6E1, the MP window's column CC/FA95,
// the resolver C1/0D4D ($9EE3..), the hand (C1/0EBA, CC/FAE3), the description, the post, and once per open (`$A86A`)
// the frames $D1:5A50. battle_hud_upload_pipeline.md.
static void bsTechHead(CtBattleHost* h) {
  uint8_t* s = h->mem; int seat = s[BR_CURRENT_CHOOSER];
  bsTechBuild(s);                                                     // C1/0C83
  for (int i = 0; i < 0x180; i += 2) s[BR_TECH_LIST_TEXT_POSTED + i] = s[BR_TECH_LIST_TEXT + i];   // C1/0C86-0C96
  for (int r = 0, k = 0; r < 6; r++)                                  // C1/0C98-0CC1
    for (int i = 0; i < 9; i++, k++) s[BR_TECH_LIST_TEXT_POSTED + 0x2A + r * 0x40 + 2 * i] = (uint8_t)bsRom8(ROM_TECH_MP_WINDOW + k);
  for (int k = 0; k < 3; k++) {                                       // C1/0CC3-0D4C
    int b = 0xA751 + k * 0x80;
    if (s[BR_PRESENT + k]) {
      bsSetNumber(s, BS_R16(s, BR_CUR_MP + k * 0x80)); bsDigits2(s); bsBlankZeros(s);
      s[b] = s[BR_DIGIT_TENS]; s[b + 2] = s[BR_DIGIT_ONES]; s[b + 0x0A] = 0xFF; s[b + 0x0C] = 0xFF;
    } else s[b + 6] = 0xFF;
  }
  { int X = (uint8_t)((uint8_t)(s[BR_TECH_SCROLL + seat] + s[BR_TECH_CURSOR + seat]) + bsRom8((long)ROM_TECH_LISTBASE + seat));   // C1/0D4D-0D61
    uint8_t slot = s[BR_TECH_LIST_SLOT + X];
    if (slot == 0xFF) {                                               // C1/0D65-0D84
      s[BR_TECH_LIST_TEXT_POSTED + 0xFA] = s[BR_TECH_LIST_TEXT_POSTED + 0xFC] = 0xFF;
      for (int i = 0; i < 7; i++) s[BR_TECH_CURSOR_REC + i] = 0xFF;
    } else {
      int rec = (bsRom16(ROM_TECH_RECOFS + ((seat << 1) & 0xFF)) + bsRom8(ROM_TECH_SLOT_RECOFS + slot)) & 0xFFFF;   // C1/0D87-0DAE
      for (int i = 0; i < 7; i++) s[BR_TECH_CURSOR_REC + i] = BS_R(s, BR_TECH_RECORDS + rec + i);   // C1/0DB0-0DD9
      static const int cost[3] = { 0x9EE6, 0x9EE8, 0x9EE9 }, cell[3] = { 0xA75B, 0xA7DB, 0xA85B };
      for (int k = 0; k < 3; k++) {                                   // C1/0DDC-0E57
        if (s[cost[k]] & 0x80) continue;
        bsSetNumber(s, s[cost[k]]); bsDigits2(s);
        if (s[BR_DIGIT_TENS] == 0x73) { s[cell[k] + 2] = 0xFF; s[cell[k]] = s[BR_DIGIT_ONES]; }
        else                   { s[cell[k]] = s[BR_DIGIT_TENS]; s[cell[k] + 2] = s[BR_DIGIT_ONES]; }
      }
    } }
  int cur = s[BR_TECH_CURSOR + seat];                                         // C1/0E5A-0E61
  bsTechHandClear(s);                                                 // C1/0E63
  if (!s[BR_TARGET_SELECT_OPEN]) {                                                   // C1/0E66-0E8A
    int Y = bsRom16(ROM_TECH_HAND_POS + ((cur << 1) & 0xFF));
    BS_W(s, BR_TECH_LIST_TEXT_POSTED + Y, 0x60); BS_W(s, BR_TECH_LIST_TEXT_POSTED + 2 + Y, 0x61); BS_W(s, BR_TECH_LIST_TEXT_POSTED + 0x40 + Y, 0x62); BS_W(s, BR_TECH_LIST_TEXT_POSTED + 0x42 + Y, 0x63);
  }
  if (s[BR_CONFIG_SKILL_INFO] & 0x80) battleSysMsgPost(h, s[BR_TECH_CURSOR_REC]);              // C1/0E8D-0E95: the description (top box)
  bsPost(s, 0xA6E1);                                                  // C1/0E99 JSL CF/FD36
  if (s[BR_TECH_STRIP_REDRAW_REQ]) {                                                    // C1/0E9D-0EB4
    for (int i = 0; i < 0x180; i++) s[BR_STRIP_FRAME + i] = (uint8_t)bsRom8(ROM_TECH_FRAME_MAP + i);
    s[BR_STRIP_UPLOAD_REQ]++; s[BR_TECH_STRIP_REDRAW_REQ] = 0;
  }
}
// C1/09B0: item row k -- record X = ($95E6 + k) x 5 -- drawn only with a count and an id: the name (CC:0B5E + 11 x id + 1:
// the `SEC / SBC $84` before the `ADC #0B5E` leaves the carry set, so the record's icon byte is skipped), C1/01A9, its ten
// codes at columns 3..12 and ':' at 14, the row above, the count (C1/0174) at 15-16 and A8 CD BE C6 ("Item") at 22-25 --
// attribute 2D when the record's +2 bit 7 is set and the chooser's bit (CC/F9FB[seat]) is clear in +4, else 29.
static void bsItemRow(uint8_t* s, int rec, int b82) {
  if (!BS_R(s, BR_ITEM_STAGE + 3 + rec) || !BS_R(s, BR_ITEM_STAGE + rec)) return;      // C1/09B2-09BC
  int id = BS_R(s, BR_ITEM_STAGE + rec);
  for (int i = 0; i < 11; i++) s[BR_NAME_BUFFER + i] = (uint8_t)bsRom8((long)ROM_ITEM_NAMES + id * 11 + 1 + i);   // C1/09BF-09D9
  s[BR_NAME_BUFFER + 0xB] = 0;
  bsNameRows(s);                                                      // C1/09E2
  uint8_t at = 0x29;                                                  // C1/09E5-09FD
  if ((BS_R(s, BR_ITEM_STAGE + 2 + rec) & 0x80) && !(BS_R(s, BR_ITEM_STAGE + 4 + rec) & bsRom8(ROM_SEAT_BIT + s[BR_CURRENT_CHOOSER]))) at = 0x2D;
  int X = b82;
  for (int y = 0; y < 10; y++, X += 2) { BS_W(s, BR_ITEM_LIST_TEXT + 0x46 + X, s[BR_NAME_BUFFER + y]); BS_W(s, BR_ITEM_LIST_TEXT + 0x47 + X, at); }   // C1/09FF-0A14
  BS_W(s, BR_ITEM_LIST_TEXT + 0x48 + X, 0x5F); BS_W(s, BR_ITEM_LIST_TEXT + 0x49 + X, at);                 // C1/0A16-0A1D
  X = b82;
  for (int y = 0; y < 11; y++, X += 2) { BS_W(s, BR_ITEM_LIST_TEXT + 6 + X, s[BR_NAME_ROW_ABOVE + y]); BS_W(s, BR_ITEM_LIST_TEXT + 7 + X, at); }   // C1/0A20-0A35
  bsSetNumber(s, BS_R(s, BR_ITEM_STAGE + 3 + rec)); bsDigits2(s); bsBlankZeros(s); // C1/0A37-0A44
  X = b82;
  BS_W(s, BR_ITEM_LIST_TEXT + 0x5E + X, s[BR_DIGIT_TENS]); BS_W(s, BR_ITEM_LIST_TEXT + 0x5F + X, at); BS_W(s, BR_ITEM_LIST_TEXT + 0x60 + X, s[BR_DIGIT_ONES]); BS_W(s, BR_ITEM_LIST_TEXT + 0x61 + X, at);
  BS_W(s, BR_ITEM_LIST_TEXT + 0x6C + X, 0xA8); BS_W(s, BR_ITEM_LIST_TEXT + 0x6D + X, at); BS_W(s, BR_ITEM_LIST_TEXT + 0x6E + X, 0xCD); BS_W(s, BR_ITEM_LIST_TEXT + 0x6F + X, at);   // C1/0A5F-0A84
  BS_W(s, BR_ITEM_LIST_TEXT + 0x70 + X, 0xBE); BS_W(s, BR_ITEM_LIST_TEXT + 0x71 + X, at); BS_W(s, BR_ITEM_LIST_TEXT + 0x72 + X, 0xC6); BS_W(s, BR_ITEM_LIST_TEXT + 0x73 + X, at);
}
// C1/095D (A = $80 = the window's top record): the item list's image $0E80 cleared to 0000, then three rows (C1/09B0).
void bsItemList(uint8_t* s, uint8_t top) {
  memset(s + BR_ITEM_LIST_TEXT, 0, 0x180);                                       // C1/0963-0971
  for (int k = 0, rec = top * 5; k < 3; k++, rec += 5) bsItemRow(s, rec, k * 0x80);   // C1/0973-09AD
}
// C1/18B0-1976, the item list's tail: the arrows when the top changed against `$9920` (up `$0EFC` unless the top is 0, down
// `$0FFC` -- the same glyph 7F, attribute A9 = V-flipped -- unless it is FA), the hand when the row or the top changed (the
// old row's cells FF, the new CC/FAE9[`$95E5`] 60-63 / 29; `$9920` follows only when the row did not change), and the post
// when either did.
static void bsItemTail(uint8_t* s) {
  int ch = 0;
  if (s[BR_ITEM_SCROLL] != s[BR_ITEM_SCROLL_DRAWN]) {                                       // C1/18B2-18B8
    if (s[BR_ITEM_SCROLL] == 0)         { s[BR_ITEM_ARROW_UP_CELL] = 0xFF; s[BR_ITEM_ARROW_DOWN_CELL] = 0x7F; s[BR_ITEM_ARROW_UP_CELL + 1] = 0xA9; s[BR_ITEM_ARROW_DOWN_CELL + 1] = 0xA9; }   // C1/18C2-18D1
    else if (s[BR_ITEM_SCROLL] == 0xFA) { s[BR_ITEM_ARROW_UP_CELL] = 0x7F; s[BR_ITEM_ARROW_DOWN_CELL] = 0xFF; s[BR_ITEM_ARROW_UP_CELL + 1] = 0x29; s[BR_ITEM_ARROW_DOWN_CELL + 1] = 0x29; }   // C1/18F1-1900
    else                        { s[BR_ITEM_ARROW_UP_CELL] = 0x7F; s[BR_ITEM_ARROW_DOWN_CELL] = 0x7F; s[BR_ITEM_ARROW_UP_CELL + 1] = 0x29; s[BR_ITEM_ARROW_DOWN_CELL + 1] = 0xA9; }   // C1/18DD-18EC
    ch++;                                                             // C1/1903
  }
  if (s[BR_ITEM_CURSOR] != s[BR_ITEM_ROW_DRAWN] || s[BR_ITEM_SCROLL] != s[BR_ITEM_SCROLL_DRAWN]) {             // C1/1905-1913
    if (s[BR_ITEM_CURSOR] == s[BR_ITEM_ROW_DRAWN]) s[BR_ITEM_SCROLL_DRAWN] = s[BR_ITEM_SCROLL];                // C1/1915
    int old = (s[BR_ITEM_ROW_DRAWN] & 0x80) ? 0 : s[BR_ITEM_ROW_DRAWN];                     // C1/1918-191D
    int X = bsRom16(ROM_ITEM_HAND_POS + ((old << 1) & 0xFF));
    BS_W(s, BR_ITEM_LIST_TEXT + X, 0xFF); BS_W(s, BR_ITEM_LIST_TEXT + 2 + X, 0xFF); BS_W(s, BR_ITEM_LIST_TEXT + 0x40 + X, 0xFF); BS_W(s, BR_ITEM_LIST_TEXT + 0x42 + X, 0xFF);   // C1/192A-1935
    s[BR_ITEM_ROW_DRAWN] = s[BR_ITEM_CURSOR];                                            // C1/1938-193B
    X = bsRom16(ROM_ITEM_HAND_POS + ((s[BR_ITEM_CURSOR] << 1) & 0xFF));       // C1/193E-1946
    BS_W(s, BR_ITEM_LIST_TEXT + X, 0x60); BS_W(s, BR_ITEM_LIST_TEXT + 2 + X, 0x61); BS_W(s, BR_ITEM_LIST_TEXT + 0x40 + X, 0x62); BS_W(s, BR_ITEM_LIST_TEXT + 0x42 + X, 0x63);   // C1/194A-195B
    BS_W(s, BR_ITEM_LIST_TEXT + 1 + X, 0x29); BS_W(s, BR_ITEM_LIST_TEXT + 3 + X, 0x29); BS_W(s, BR_ITEM_LIST_TEXT + 0x41 + X, 0x29); BS_W(s, BR_ITEM_LIST_TEXT + 0x43 + X, 0x29);   // C1/195E-1969
    ch++;                                                             // C1/196C
  }
  if (ch) bsPost(s, 0x0E80);                                          // C1/196E-1972 JSL CF/FD6A
}
// C1/17A1 (Up on row 0) / C1/17BF (Down on row 2) / C1/17D1 (L) / C1/17B3 (R): the list redrawn at `$80` (C1/095D), then
// `$991F = $9920 = FF` so the tail redraws the arrows and the hand. (C1/17A1's first `BEQ` goes to the redraw: at the top
// the list is redrawn without a move; its second `BEQ` is never taken.)
void bsItemScrollRedraw(uint8_t* s, uint8_t top) { bsItemList(s, top); s[BR_ITEM_ROW_DRAWN] = 0xFF; s[BR_ITEM_SCROLL_DRAWN] = 0xFF; }

// The pass head, C1/0C2D, before the key: `$95DB` = 0 the command row (C1/0C49-0C80), 1 the Tech list (C1/0C40 -> C1/0EE1,
// then C1/0C83-0EB7), 2 nothing (C1/0C46 JMP C1/103D).
void battleMenuPassHead(CtBattleHost* h) {
  uint8_t* s = h->mem;
  // (C1/0C2D-0C30 `LDA $95D5 / JSL CF/FD9E` stores CC/F8ED[$95D5 x 2] in the direct page's $A2 with a 16-bit A whose high
  //  byte is the caller's; C1/0299 and C1/05A7 load $A2 again before they read it.)
  if (s[BR_MENU_SUBMODE] == 1) {
    // C1/0C40: the grey pass C1/0EE1 (with the rows' attributes), then C1/0C83: the list's image, the resolver C1/0D4D, the
    // hand and C1/0E8D `LDA $A0DB / BPL / LDA $9EE3 / JSL CD/0027` -- the tech's description into the top box, deduped by
    // $CD06 (an empty row posts FF, which only resets the latch) -- on every pass the list is up, so a cursor move shows
    // one pass after the key that made it (battle_top_message_box.md sec. 2.1).
    battleTechGreyPass(h, s[BR_CURRENT_CHOOSER], NULL, 1);
    bsTechHead(h);
    return;
  }
  if (s[BR_MENU_SUBMODE]) return;                                              // C1/0C46 / C1/0C4C: the item list
  // C1/0C4E-0C5F: a head cursor that moved since the last rebuild (`$A6DD != $A6DF`) takes `$A6DF := $A6DD`, the frames'
  // base C1/1C3A and the rebuild C1/0299 (C1/0560 sets the chooser, so `$95D5` follows an L/R one pass late). Otherwise
  // C1/05A7 refreshes one seat and C1/0872 redraws the hand (`$A43F`). battle_hud_upload_pipeline.md, "Source notes".
  if (s[BR_READY_QUEUE_HEAD] != s[BR_READY_HEAD_DRAWN]) {
    s[BR_READY_HEAD_DRAWN] = s[BR_READY_QUEUE_HEAD];                                            // C1/0C56
    battleHudChromeBase(s);                                           // C1/0C59 JSR C1/1C3A
    bsRebuild(s);                                                     // C1/0C5C JSR C1/0299
  } else {
    bsSeatRefresh(s);                                                 // C1/0C61
    if (s[BR_CMD_HAND_REDRAW_REQ] && !(s[BR_READY_QUEUE_HEAD] & 0x80)) bsCmdHand(s);               // C1/0C64-0C6E
  }
  if (s[BR_CURRENT_CHOOSER] & 0x80) battleHudChromeBase(s);                       // C1/0C71-0C76
  bsPost(s, 0x0CC0);                                                  // C1/0C79 JSL CF/FD02
  s[BR_STRIP_UPLOAD_REQ]++;                                                        // C1/0C7D
}
// For a render host that patches a captured WRAM's queue (CT_BATTLE_RENDER_SETACT): what the ROM does in answer on its next
// pass with the command row up -- C1/0C4E's rebuild (`$A6DF := $A6DD`, C1/1C3A, C1/0299: the windows, the frames, the
// chooser, the hand) and the post C1/0C79 / C1/0C7D -- so the images the strip is drawn from are the ROM's for that queue.
void CtBattleHudChromeRebuild(uint8_t* mem) {
  if (!mem || mem[BR_MENU_SUBMODE]) return;
  mem[BR_READY_HEAD_DRAWN] = mem[BR_READY_QUEUE_HEAD];
  battleHudChromeBase(mem); bsRebuild(mem);
  if (mem[BR_CURRENT_CHOOSER] & 0x80) battleHudChromeBase(mem);
  bsPost(mem, 0x0CC0); mem[BR_STRIP_UPLOAD_REQ]++;
}
// C1/1979 -> C1/19C0-19D4 / C1/1A82-1A9F / C1/1ABA-1ADA: hand sprite `sp` on combatant `cmb` --
//     OAM.x = $1D0C,A + $9708,A - 10     OAM.y = $1D23,A + $9713,A     ($0900 &= CC:FB8D[sp] = FE FB EF BF: shown)
static void battleTargetHandSprite(CtBattleHost* h, int sp, int cmb) {
  int ofx, ofy;
  if (!CtBattleCursorOfs(h, cmb, &ofx, &ofy)) return;           // no ROM record: not placed (the absent-render boundary)
  int fx = h->mvInited ? BT_LIVEX(h, cmb) : h->mem[BR_FOOT_X + cmb];
  int fy = h->mvInited ? BT_LIVEY(h, cmb) : h->mem[BR_FOOT_Y + cmb];
  h->handOam[sp].x = (uint8_t)((fx + ofx - 0x10) & 0xFF);
  h->handOam[sp].y = (uint8_t)((fy + ofy) & 0xFF);
  h->handOam[sp].cmb = (uint8_t)cmb;
  h->handVis |= (uint8_t)(1u << sp);
}
// C1/1979 past its `$9613` gate: the target hand in OAM entries 0-3. `$0900 |= 55` parks all four (C1/198A); a second
// lit actor (C1/19AC `LDA $A62E / BMI`) takes the multi arm C1/1A7B, a page of $A62D from `$960B` (only C1/1AF8 stores
// it); else the single arm C1/19B4. battle_multitarget_cursor.md secs. 2-3, 10-11; tools/target_hand_page_cmp.py.
static void battleTargetHandBuild(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int set[11], n = CtBattleTargetHandSet(h, s, set, 11);
  h->handVis = 0;                                                // C1/198A-198F: all four parked
  for (int k = 0; k < 4; k++) h->handOam[k].attr = 0x32;         // C1/1992-199D LDA #32 / STA $0703,$0707,$070B,$070F
  h->handPage = 0xFF;
  if (n >= 2) {                                                  // C1/1A7B
    battleTargetHandSprite(h, 0, set[0]);
    uint8_t p = s[BR_TARGET_HAND_PAGE], sp = 1;                               // C1/1AA2-1AAB
    h->handPage = p;
    for (;;) {
      if (p < n) battleTargetHandSprite(h, sp, set[p]);          // C1/1AAD-1ADA (an FF entry: no sprite, the slot used)
      p++;
      if (p == 3 || p == 6) break;
      if (++sp == 4) break;
    }
    s[BR_TARGET_HAND_PAGE] = (p == 6) ? 0 : p;                                // C1/1AF1-1AF8
  } else if (n == 1) {
    battleTargetHandSprite(h, 0, set[0]);                        // C1/19B4-19D4 ... C1/1A4B `AND #FE`
    // C1/1A53-1A76, the single arm's tail: a hand just placed or moved (`$A4EE`) in a one-hand list (`$960A`) moves the
    // battle windows out of its way -- `$EC` 0 and `$0701` < 2D: INC $EC; `$EC` set and `$0701` >= 9C: STZ $EC. The
    // NMI's CD/093A takes the new `$EC`. battle_hud_strip_position.md.
    if (s[BR_TARGET_HAND_MOVED]) {                                             // C1/1A53 LDA $A4EE / BEQ
      s[BR_TARGET_HAND_MOVED] = 0;                                             // C1/1A58
      if (s[BR_TARGET_ONE_HAND] && (h->handVis & 1)) {                       // C1/1A5B LDA $960A / BEQ
        int y = h->handOam[0].y;                                 // $0701
        if (!s[BR_BAND_SIDE_REQ]) { if (y < 0x2D) s[BR_BAND_SIDE_REQ]++; }           // C1/1A60-1A6B
        else if (y >= 0x9C) s[BR_BAND_SIDE_REQ] = 0;                       // C1/1A6F-1A76
      }
    }
  }
}
// C1/17DD, after the key (`b1115` = C1/1153's own bracket write C1/1115, NULL when C1/1153 took another arm): `$95D5`
// bit 7 -> C1/1AFE (parked); `$9609` -> C1/1979 (the hand); `$95DB` = 1 -> C1/17FE; 2 -> C1/18B0 and 0 -> C1/1B14 write
// no entry. battle_multitarget_cursor.md; tools/target_hand_page_cmp.py.
void battleMenuPassTail(CtBattleHost* h, const CtBattleOamEntry* b1115) {
  uint8_t* s = h->mem;
  CtBattleOamEntry e[4];
  int wasOn = h->brkOn, wasX = h->brkOam[0].x, wasY = h->brkOam[0].y;
  if (b1115) {                                                   // C1/1167 JSR C1/1115
    h->brkOn = 1; h->handVis = 0;
    for (int k = 0; k < 4; k++) { h->brkOam[k].x = b1115[k].x; h->brkOam[k].y = b1115[k].y; h->brkOam[k].name = b1115[k].name; h->brkOam[k].attr = b1115[k].attr; }
  }
  // C1/17DD -> C1/1979 -> C1/19D7-1A47 (after the input): the attack's picker ($9609 set, $95DB == 0 -- the tech picker
  // keeps 1) on one enemy posts its name into the top box: `$0200 := the enemy id`; with a SightScope/Relic seat ($9F34)
  // and the enemy's $9F2C bit, `$0201-04 := its HP cur / max` and message 0B (name + HP), else 0C (name); the key is FF
  // for the ids E1:DE80 marks (no box), else the combatant (battle_top_message_box.md sec. 2.3).
  if (s[BR_TARGET_SELECT_OPEN] && !(s[BR_TARGET_NONE_LIT] & 0x80) && s[BR_MENU_SUBMODE] == 0 && s[BR_TARGET_GROUP] == 7) {
    int t = battleSelectedEnemy(s);
    if (t >= 3 && t < 11) {
      long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      int tb = battleBlock(t), id = s[tb + 0];
      s[FR_TEXT_ARGS] = (uint8_t)id;
      uint8_t key = (rom && rl > ROM_ENEMY_NO_NAME_BOX + id && CtRomByte(rom, 0x400000L, (long)(ROM_ENEMY_NO_NAME_BOX + id))) ? 0xFF : (uint8_t)t;
      if (s[BR_SCOPE_WEARERS] && s[BR_HP_READABLE_BY_COMBATANT + t]) {
        for (int i = 0; i < 4; i++) s[FR_TEXT_ARGS + 1 + i] = s[tb + 3 + i];   // C1/1A1C: $5E30-33,X
        battleTargetMsgPost(h, key, 0x0B);
      } else battleTargetMsgPost(h, key, 0x0C);
    }
  }
  // The tail's part of the strip's images (C1/17DD): a target being picked over the Tech list clears the list's hand
  // (C1/1979 -> C1/1987 `JSR C1/0EBA`, unless the list emptied, `$9613` bit 7) -- not posted: the head's post of the same
  // pass carries it, the DMA reads the buffer at the NMI; the item list's arrows and hand (C1/18B0-1976), posted.
  if (!(s[BR_CURRENT_CHOOSER] & 0x80)) {                                     // C1/17DD-17E2
    if (s[BR_TARGET_SELECT_OPEN]) {
      if (!(s[BR_TARGET_NONE_LIT] & 0x80) && s[BR_MENU_SUBMODE] == 1) bsTechHandClear(s);
      if (!(s[BR_TARGET_NONE_LIT] & 0x80)) { h->brkOn = 0; battleTargetHandBuild(h); }   // C1/1979 (else C1/1AFB: untouched)
    }
    else if (s[BR_MENU_SUBMODE] == 1) {                                   // C1/17FE: C1/1115 again (C1/18AA) or the partners' hands
      h->handVis = 0;
      h->brkOn = (uint8_t)CtBattleBracketBuild(h, s, e);
      if (h->brkOn) for (int k = 0; k < 4; k++) { h->brkOam[k].x = e[k].x; h->brkOam[k].y = e[k].y; h->brkOam[k].name = e[k].name; h->brkOam[k].attr = e[k].attr; }
      // C1/17FE-180D `LDA $9EE3 / CMP #39 / BCS` and `LDA $9EE7 / CMP #FF / BEQ`: a combo tech with its partners present
      // -> C1/180F, the partners' hands: entries 0-2 (name 00, attribute 32) on `$95D5`, `$9EE7 & 0F` and `$9EE7 >> 4`
      // (unless F), each at `$1D0C,X + $9708,X - 10` / `$1D23,X + $9713,X`. battle_multitarget_cursor.md.
      else if (s[BR_TECH_CURSOR_REC] >= 0x39 && s[BR_TECH_CURSOR_REC + 4] != 0xFF) {
        h->handPage = 0xFF;
        // C1/1825-182D `LDA #32 / STA $0703 / $0707 / $070B`: the three take palette 1 on every rebuild, so with `$9F46` = 0A
        // (CF/E6AA's palette 5 on the other three frames) the hands blink. MEASURED on the rule's cartridge, playthrough
        // leg 119 (Ice Sword, Crono's combo with Marle): `$0703` 32 on f23024, 3A on f23025; the port kept 3A (140 px).
        for (int k = 0; k < 3; k++) h->handOam[k].attr = 0x32;
        battleTargetHandSprite(h, 0, s[BR_CURRENT_CHOOSER]);                   // C1/1839-1851
        battleTargetHandSprite(h, 1, s[BR_TECH_CURSOR_REC + 4] & 0x0F);            // C1/1854-186E
        if ((s[BR_TECH_CURSOR_REC + 4] & 0xF0) != 0xF0) battleTargetHandSprite(h, 2, s[BR_TECH_CURSOR_REC + 4] >> 4);   // C1/187B-18A4
      }
    }
    else if (s[BR_MENU_SUBMODE] == 2) bsItemTail(s);
  } else { h->brkOn = 0; h->handVis = 0; }                       // C1/1AFE: `$0900 |= 55`, Y = F0
  // CT_BATTLE_TRACE: `bracket f<N> seat<S> oam=XX YY NN AA ...` (or `bracket f<N> off`) whenever a rebuild changes it --
  // the cartridge's `--monitor 7E0700:16 --diff --writer` (C1:1144 writes, C1:1B14 hides).
  if (getenv("CT_BATTLE_TRACE") && (h->brkOn != wasOn || (h->brkOn && (h->brkOam[0].x != wasX || h->brkOam[0].y != wasY)))) {
    if (!h->brkOn) fprintf(stderr, "bracket f%d off\n", h->frames);
    else fprintf(stderr, "bracket f%d seat%d oam=%02X %02X %02X %02X  %02X %02X %02X %02X  %02X %02X %02X %02X  %02X %02X %02X %02X\n",
                 h->frames, s[BR_CURRENT_CHOOSER], h->brkOam[0].x, h->brkOam[0].y, h->brkOam[0].name, h->brkOam[0].attr,
                 h->brkOam[1].x, h->brkOam[1].y, h->brkOam[1].name, h->brkOam[1].attr, h->brkOam[2].x, h->brkOam[2].y,
                 h->brkOam[2].name, h->brkOam[2].attr, h->brkOam[3].x, h->brkOam[3].y, h->brkOam[3].name, h->brkOam[3].attr);
  }
}
// CD/0027 -> CD/0310, the system message post (table CC:3A09): refused while `$CD1D`, deduped on `$CD06` (FF resets it),
// then CD/025E (`STA $020C`, the tile buffer $B400-$B7FF cleared, `JSL C2/0003`) and `LDA #10 / STA $CCEC / INC $CA24 /
// LDA #01 / STA $CD05`. C2/0003 / C2/0009 are vwf.c; g_btMsg7F keeps $7F:0200. battle_message_window.md.
uint8_t g_btMsg7F[0x201];
void battleMsgVwfBegin(CtBattleHost* h) {                // `JSL C2/0003`
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (rom) CtVwfBeginBanks(h->mem, g_btMsg7F, (long)sizeof g_btMsg7F, rom, rl);
}
void battleMsgVwfRun(CtBattleHost* h, uint8_t quota) {   // `STA $0213 / JSL C2/0009`
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  h->mem[BR_MSG_CHAR_QUOTA] = quota;
  if (rom) CtVwfRunBanks(h->mem, g_btMsg7F, (long)sizeof g_btMsg7F, rom, rl);
}
void battleMsgPostTail(CtBattleHost* h, uint8_t id) {
  uint8_t* s = h->mem;
  s[BR_MSG_ID] = id; s[BR_MSG_DWELL_ON] = 0; s[FR_TEXT_NUMBER_HEX] = 0;
  s[BR_MSG_DEST_PTR] = 0x00; s[BR_MSG_DEST_PTR + 1] = 0xB4; s[BR_MSG_DEST_PTR + 2] = 0x7E;
  s[MR_VWF_MODE] = 0;
  memset(s + BR_MSG_STRIP, 0, 0x400);                                // CD/0239
  battleMsgVwfBegin(h);                                        // CD/0278 JSL C2/0003
  h->sysMsgOpenT = 0;                                          // (the typewriter's count: nothing typed yet)
}
// The message window's tilemap rows, CC/E4FC-E563 (the boot): a WRAM image of twelve rows at $7E:7FFD, rows 24.. of the
// tilemap at VRAM $7800. The frame's rows (D1:5D50) are written by the field window's rule (C0/29F7). The image is the
// boot's alone, so the picture reads CtBattleMsgWindowRows. battle_message_window.md.
static void battleMsgWindowImageAt(uint8_t* b) {                 // b = the image's first byte ($7E:7FFD)
  for (int x = 0; x < 0x100; x += 2) { b[x] = 0xFF; b[x + 1] = 0x29; }
  for (int k = 0; k < 16; k++) {
    b[0x40 + 2 * k] = (uint8_t)(0x00 + k); b[0x60 + 2 * k] = (uint8_t)(0x30 + k);
    b[0x80 + 2 * k] = (uint8_t)(0x10 + k); b[0xA0 + 2 * k] = (uint8_t)(0x40 + k);
  }
  uint8_t* f = b + 0x100;
  #define MW(row, col, w) do { f[(row) * 0x40 + (col) * 2] = (uint8_t)(w); f[(row) * 0x40 + (col) * 2 + 1] = (uint8_t)((w) >> 8); } while (0)
  MW(0, 0, 0x00F0); MW(1, 0, 0x00F4); MW(2, 0, 0x00F8);
  for (int k = 0; k < 15; k++) { MW(0, 1 + 2 * k, 0x00F1); MW(0, 2 + 2 * k, 0x00F2); MW(2, 1 + 2 * k, 0x00F9); MW(2, 2 + 2 * k, 0x00FA); }
  for (int k = 0; k < 7; k++) { MW(1, 1 + 4 * k, 0x00FC); MW(1, 2 + 4 * k, 0x00FD); MW(1, 3 + 4 * k, 0x03FC); MW(1, 4 + 4 * k, 0x03FD); }
  MW(1, 29, 0x00FC); MW(1, 30, 0x00FD);
  MW(0, 31, 0x00F3); MW(1, 31, 0x00F5); MW(2, 31, 0x00FB);
  #undef MW
  for (int x = 0xC0; x < 0x200; x += 2) { f[x] = 0xFF; f[x + 1] = 0x29; }
}
void battleMsgWindowImage(uint8_t* s) { battleMsgWindowImageAt(s + BR_MSG_WINDOW_ROWS); }
const uint8_t* CtBattleMsgWindowRows(void) {
  static uint8_t rows[0x300]; static int made = 0;
  if (!made) { battleMsgWindowImageAt(rows); made = 1; }
  return rows;
}
int CtBattleMsgItem(void) { return g_btMsg7F[B7_TEXT_ARGS]; }
void battleSysMsgPost(CtBattleHost* h, uint8_t id) {
  uint8_t* s = h->mem;
  if (s[BR_NAME_BOX_UP] | s[BR_NAME_BOX_UP + 1]) return;                           // D0310 (16-bit X: an enemy name box is up -> refused)
  if (id == s[BR_MSG_LAST_ID]) return;                                 // D0316
  s[BR_MSG_LAST_ID] = id;                                              // D031B
  if (id == 0xFF) return;                                      // D031E
  s[BR_MSG_TABLE_PTR] = 0x09; s[BR_MSG_TABLE_PTR + 1] = 0x3A; s[BR_MSG_TABLE_PTR + 2] = 0xCC;        // D0322-D032B
  battleMsgPostTail(h, id);                                    // CD/025E
  s[BR_MSG_WINDOW_PRESET] = 0x10; s[BR_TILEMAP_UPLOAD_REQ]++; s[BR_MSG_DRAW_STATE] = 1;                // D0332-D033C
}
// CD/02D8 (CD/002D, message 0B = the target's name and HP) / CD/02CB (CD/0030, message 0C = the name): the value passed
// is only a dedup key into the shared latch $CD06 -- the message is fixed -- over table CE:EF11 (battle_top_message_box.md
// sec. 1): `LDX $CD1D / BEQ / RTL`, `CMP $CD06 / BEQ / STA $CD06 / CMP #FF / BEQ`, `$020D-F := 11 EF CE`, CD/025E with
// `$020C := msg`, `$CCEC := 10 / INC $CA24 / $CD05 := 1`.
void battleTargetMsgPost(CtBattleHost* h, uint8_t key, uint8_t msg) {
  uint8_t* s = h->mem;
  if (s[BR_NAME_BOX_UP] | s[BR_NAME_BOX_UP + 1]) return;                           // D02D8 / D02CB
  if (key == s[BR_MSG_LAST_ID]) return;                                // D02E4
  s[BR_MSG_LAST_ID] = key;
  if (key == 0xFF) return;                                     // D02EC
  s[BR_MSG_TABLE_PTR] = 0x11; s[BR_MSG_TABLE_PTR + 1] = 0xEF; s[BR_MSG_TABLE_PTR + 2] = 0xCE;        // D02F0-D02F9
  battleMsgPostTail(h, msg);                                   // D02FB-D02FF (A = $53 = 0B / 0C)
  s[BR_MSG_WINDOW_PRESET] = 0x10; s[BR_TILEMAP_UPLOAD_REQ]++; s[BR_MSG_DRAW_STATE] = 1;                // D0302-D030C
}
// How many characters C2/0009 types for the posted string -- one per CD/04DF step: a character, a dictionary substring
// (21-9F, DE:FA00) expanded, code 12 01 the 11 bytes of the enemy name the cursor [$0200] names (C2/5AD0, EF padding
// included), code 0E the digits of the 16-bit number at the cursor ($0201, then $0203; C2/5985), 00 the end
// (battle_top_message_box.md sec. 3).
int CtBattleMsgLen(const uint8_t* s) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || !s || s[BR_MSG_TABLE_PTR + 2] < 0xC0) return 0;
  long bank = (long)(s[BR_MSG_TABLE_PTR + 2] - 0xC0) << 16;
  long tp = bank + (s[BR_MSG_TABLE_PTR] | (s[BR_MSG_TABLE_PTR + 1] << 8)) + 2L * s[BR_MSG_ID];
  if (tp + 1 >= rl) return 0;
  long a = bank + (CtRomByte(rom, 0x400000L, (long)(tp)) | (CtRomByte(rom, 0x400000L, (long)(tp + 1)) << 8));
  int n = 0, cur = 0x0201;
  for (int guard = 0; guard < 256 && a < rl; guard++) {
    uint8_t v = CtRomByte(rom, 0x400000L, (long)(a++));
    if (v == 0x00) break;
    if (v == 0x12) { if (a < rl && CtRomByte(rom, 0x400000L, (long)(a++)) == 0x01) n += 11; continue; }
    if (v == 0x0E) { char b[8]; n += snprintf(b, sizeof b, "%d", s[cur] | (s[cur + 1] << 8)); cur += 2; continue; }
    if (v >= 0x21 && v <= 0x9F) {
      long dp = ROM_TEXT_DICT_PTRS + (long)(v - 0x21) * 2;
      if (dp + 1 >= rl) continue;
      long ds = ROM_TEXT_DICT_PTRS + ((CtRomByte(rom, 0x400000L, (long)(dp)) | (CtRomByte(rom, 0x400000L, (long)(dp + 1)) << 8)) - 0xFA00);
      if (ds >= 0 && ds < rl) n += CtRomByte(rom, 0x400000L, (long)(ds));
      continue;
    }
    n++;
  }
  return n;
}
// The two frame services that carry a posted box: D1/E7EC-E80C (the dwell `$CCEB`, the close) and CD/04DF-04FC (the box
// tick: `JSL C2/0009`, `$CD05`, the dwell armed by CD/01A5). CD/04DF's callers are CD/3E89 and CD/04DB; a C1/007E that
// hands back to neither types nothing. Returns which (0: the step runs). battle_message_window.md sec. 6.
int battleTypewriterHeld(const CtBattleHost* h, int opened) {
  // (`opened`: C1/4058 ran in the last frame's main thread. A path of the port that makes that INC at the action's own
  // open has the wait two frames behind it already.)
  if (opened && !(h->actActive && h->frames - h->actStart >= 1)) return 1;      // C1/405F
  if (h->victoryHold >= 1 && h->victoryHold <= 3) return 4;                     // C1/358E, 3596, 359E (the count steps later in the frame)
  if (h->handoffLeft > 0) return 5;                                             // CF/FCFB (battleFbe5Begin .. battleFbe5Step's end)
  if (!h->actActive) return 0;
  int rel = h->frames - h->actStart;
  if (rel == 9) return 2;                                                       // C1/4841
  if ((h->actEndByScript || h->actScriptEnd) && h->actEndRel > 0) {
    int e2 = h->actEndRel + 1 + h->actEndHold;                                  // C1/40E1's last return (C1/40E4)
    if (rel > e2 && rel <= h->actSpan) return 3;                                // C1/4116 .. C1/41B7
  }
  return 0;
}
