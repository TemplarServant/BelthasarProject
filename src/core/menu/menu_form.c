// menu_form.c -- the Form screen (menu screen 5) and the exchange with reserves (screen 7), out of menu.c (D8).
#include <string.h>
#include "rom_tables.h"
#include "romview.h"
#include "menu.h"
#include "lz.h"            // ct_lz_decompress_bounded: the exchange's BG3 characters (FF/F677's C3/0002)
#include "vwf.h"           // CtVwfBegin / CtVwfRun: C2/57DF / C2/5823, the exchange prompt's proportional text
#include "menu_priv.h"   // the helpers menu.c shares with the menu_*.c files
#include "menu_ram.h"
#include "bank7f_ram.h"
#include "battle_ram.h"


// ---------------------------------------------------- Screen 5 = Form / party exchange (C2/C621)
// `cursor` = the slot the hand rests on ($0054); `picked` = the first-picked slot (-1 = none). C2/C649 starts the
// cursor on the first cell of C2/CD2B's array that is neither locked (0x40) nor empty (0x80): `LDA $0F02,X / AND #C0 /
// BNE ->loop / STX $54`. menu2_form_screen.md.
int CtMenuFormEntryCell(const uint8_t* mem, const uint8_t* glb) {
  uint8_t fp[9];
  CtMenuFormPanels(mem, glb, fp);
  for (int k = 0; k < 3; k++) if (!(fp[k] & 0xC0)) return k;
  return 0;
}
// ---------------------------------------------------- Screen 7 = the exchange with reserves (C2/C7A6)
// Menu mode 5 (C2/808F[5] = $07): the field's Y at storyline >= 0x49 (C0/1985 -> C0/19CE) and the script op `C8 00`
// (C0/0D04 -> C0/19C7). The Form's machinery (C2/C6B9, C2/C805, C2/C70C) run with $0D36 = $71 = 0, on the menu's WRAM
// (menu2_form_screen.md 2.3-2.11).

// C2/CD2B: `$0F02..$0F0A = 80`, `STZ $0F0B`; the actives compacted from $0F02 (`slot | 40` when $7F01DF & FF/F9BB[id]
// locks the character, which also takes it out of $0F0B); with $0D36 = 0 the reserves $2983..$2988 compacted from $0F05
// and their count in $0F0C (C2/CD72-CD96). With $0D36 != 0 the reserve scan is skipped and $0F0C is left alone.
void CtMenuExchRoster(uint8_t* mem, const uint8_t* glb) {
  if (!mem) return;
  for (int i = 0; i < 9; i++) mem[MR_FORM_PANEL + i] = 0x80;             // 2CD2E-2CD3D
  mem[MR_FORM_FREE_ACTIVE_COUNT] = 0; mem[MR_FORM_RESERVE_COUNT] = 0;                                // 2CD40 STZ $0F0B (16-bit: $0F0C too)
  int y = 0;
  for (int x = 0; x < 3; x++) {                                    // 2CD45-2CD70
    uint8_t a = mem[BR_PARTY_CHAR_ID + x];
    if (a & 0x80) continue;                                        // 2CD4F BMI
    mem[MR_FORM_FREE_ACTIVE_COUNT]++;                                                 // 2CD51
    uint8_t v = (uint8_t)x;
    if (glb && (glb[B7_PARTY_LOCKED] & MFORM_LOCKMASK(a))) { mem[MR_FORM_FREE_ACTIVE_COUNT]--; v |= 0x40; }   // 2CD55-2CD62
    mem[MR_FORM_PANEL + y++] = v;                                         // 2CD64-2CD69
  }
  if (mem[MR_FORM_RESERVE_OFF]) return;                                         // 2CD72 LDA $0D36 / BNE ->2CD99
  int r = 0;
  for (int x = 3; x < 9; x++) {                                    // 2CD7D-2CD90
    if (mem[BR_PARTY_CHAR_ID + x] & 0x80) continue;                          // 2CD84 BMI
    mem[MR_FORM_PANEL + 3 + r++] = (uint8_t)x;                                // 2CD86-2CD8C (`ORA $00`, $00 = 0 on this entry)
  }
  mem[MR_FORM_RESERVE_COUNT] = (uint8_t)r;                                        // 2CD96 STY $0F0C
}
// C2/C649 (screen 7 enters it with X = 0, C2/C7BE): the first panel entry that is neither locked nor empty, over all
// nine (with every active member locked the hand starts on the reserve column), then both picks to FF and `INC $68`.
void CtMenuExchEntry(uint8_t* mem) {
  if (!mem) return;
  int x = 0;
  while (x < 9 && (mem[MR_FORM_PANEL + x] & 0xC0)) x++;                  // 2C648-2C64E
  mem[MR_CURSOR_CELL] = (uint8_t)(x < 9 ? x : 0);                          // 2C650 STX $54
  mem[MR_FORM_PICK_FIRST] = 0xFF; mem[MR_FORM_PICK_SECOND] = 0xFF;                          // 2C652-2C657
}
// The screen's setup list copies the cursor graph $FF:B77A (a length byte 2A, then seven 6-byte cells: hand X, hand Y,
// up, down, left, right; bit 7 of a neighbour = "ran off the reserve list") to $7E:9380 verbatim. The X menu's Form
// overwrites the hand X with 38 (C2/CB18); screen 7 keeps the table's 08 / E8.
void CtMenuExchGraph(uint8_t* mem, const uint8_t* rom, long romLen) {
  if (!mem || !rom || romLen < 0x3FB77A + 43) return;
  CtRomCopy(mem + MR_NAV_NODE, rom, romLen, ROM_EXCHANGE_NAV, 42);
}
// The exchange's BG3 wave: C2/CE86 runs `JSL FF/F677` (C3/0002 unpacks $FF:E8DC to $7E:B000, the map at $7E:4E00 from
// $FF:F6F2, $0D0E = 01FF) and queues the uploads (C2/CE96, $FF:FC14); C2/CE9D spawns the task C2/CECE, `JSL FF/F716`
// every second frame. HOFS comes by HDMA from $9240 + 2 * (y & 15). menu2_form_screen.md 2.11.
void CtMenuExchWaveInit(uint8_t* m, const uint8_t* rom, long romLen) {
  if (!m || !rom || romLen < ROM_EXCHANGE_WAVE_TBL + 0x7F) return;
  { static uint8_t out[0x10000]; size_t n = ct_lz_decompress_bounded(rom, (size_t)romLen, out, sizeof out, ROM_EXCHANGE_WAVE_PACKET);
    if (n > 0x5000) n = 0x5000;
    memcpy(m + MR_FORM_WAVE_CHR, out, n); }                                  // 3FF678-3FF690 JSL C3/0002
  m[MR_BG3_VOFS] = 0xFF; m[MR_BG3_VOFS + 1] = 0x01;                              // 3FF694-3FF697
  int y = MR_BG3_MAP_BUF;
  for (int k = 0; k < 6; k++) {                                    // 3FF69A-3FF6CA
    int row = y, v = CtRomByte(rom, 0x400000L, (long)(ROM_EXCHANGE_MAP_ROWS + 2 * k)) | (CtRomByte(rom, 0x400000L, (long)(ROM_EXCHANGE_MAP_ROWS + 1 + 2 * k)) << 8);
    for (int i = 0; i < 16; i++, v++, y += 2) { m[y] = (uint8_t)v; m[y + 1] = (uint8_t)(v >> 8); }
    for (int i = 0; i < 0x20; i++) m[y + i] = m[row + i];          // 3FF6BA-3FF6BF MVN, $20 bytes
    y += 0x20;
  }
  for (int i = 0; i < 0x680; i++) m[MR_BG3_MAP_BUF + 0x180 + i] = m[MR_BG3_MAP_BUF + i];   // 3FF6CC-3FF6D5: byte by byte, over itself
  CtRomCopy(m + MR_CGRAM_SHADOW + 2 * 24, rom, romLen, ROM_EXCHANGE_WAVE_COLOURS, 16);                          // 3FF6D8-3FF6E1
  CtRomCopy(m + MR_HDMA_CH2_TABLE, rom, romLen, ROM_EXCHANGE_TM_HDMA, 8);                           // 3FF6E4-3FF6ED
  m[MR_FORM_WAVE_PHASE] = 0; m[MR_FORM_WAVE_TICK] = 0;                                    // 2CEA8 STZ $0F10 (16-bit)
  CtRomCopy(m + MR_FORM_WAVE_RECORDS, rom, romLen, ROM_EXCHANGE_HDMA_SEED, 12);                          // 2CEB4-2CEBD MVN $7E,$FF
}
// The prompt's text (C2/C9E5): string 4, or 5 when $0D7C is set, of the table $FF:CF3B, drawn by C2/F905 through the
// VWF (C2/57DF / C2/5823) into the strip $7E:5E00 and laid by C2/FBB4 at BG1 (6, 21) and (6, 23). The prompt's figure:
// C2/F422 record 0x48 of the type-1 table ($E4:F000 header index 0x4F) at y 202, x 32, attr 20 (C2/F871).
// menu2_form_screen.md.
void CtMenuExchPrompt(uint8_t* m, const uint8_t* rom, long romLen) {
  if (!m || !rom || romLen < 0x3FD010) return;
  memset(m + MR_VWF_STRIP_BUF, 0, 0x800);                                    // (the strip as the init left it: zero)
  m[BR_MSG_ID] = (m[MR_EXCHANGE_REFUSED] | m[MR_EXCHANGE_REFUSED + 1]) ? 5 : 4;                     // 2CA72-2CA7B
  m[MR_VWF_STRIP] = 0x00; m[MR_VWF_STRIP + 1] = 0x5E;                              // 2CA7E-2CA81
  m[BR_MSG_TABLE_PTR] = 0x3B; m[BR_MSG_TABLE_PTR + 1] = 0xCF; m[BR_MSG_TABLE_PTR + 2] = 0xFF;            // 2CA84-2CA8C
  m[MR_VWF_MODE] = 0x81;                                                // 2F905-2F911 (C2/F905: LDA #81)
  m[BR_MSG_DEST_PTR] = m[MR_VWF_STRIP]; m[BR_MSG_DEST_PTR + 1] = m[MR_VWF_STRIP + 1]; m[BR_MSG_DEST_PTR + 2] = 0x7E;  // 2F914-2F91C
  CtVwfBegin(m, rom, romLen);                                      // 2F91F JSL C2/0003
  for (int guard = 0; guard < 16; guard++) {
    m[BR_MSG_CHAR_QUOTA] = 0x20;                                              // 2F923-2F925
    if (CtVwfRun(m, rom, romLen) < 0) break;                       // 2F928 JSL C2/0009
    if (m[BR_MSG_ENGINE_ANSWER] != 5) break;                                     // 2F92C-2F931
    m[BR_MSG_DEST_PTR + 1] = (uint8_t)(m[BR_MSG_DEST_PTR + 1] + 4);                          // 2F933-2F93F
  }
  static const struct { int x, a; } lines[2] = { { 0x334C, 0x0100 }, { 0x33CC, 0x0121 } };   // 2CABA-2CACF
  for (int l = 0; l < 2; l++) {                                    // C2/FBB4
    int x = lines[l].x, a = lines[l].a;
    for (int k = 0; k < 8; k++, x += 2) {
      int v = a & 0x33EF, u = v | 0x10;
      m[x] = (uint8_t)v; m[x + 1] = (uint8_t)(v >> 8); m[x + 0x40] = (uint8_t)u; m[x + 0x41] = (uint8_t)(u >> 8);
      a = (u + 1) & 0xFFEF;
    }
  }
}
// FF/F716, one step of the task: `$0F10`, `$0F11` up (8-bit); every fourth (`$0F11 & 3` = 0) `$0D0C` up, `$0D0E` down and
// `$0F10` back by two (all 8-bit). Then 16-bit: `$00 = $0D0C`, X = `($0F10 * 2) & 3E` -- the `ASL` leaving bit 15 of the word
// in the carry -- Y = `$51`, and while Y < $20: `$9240,Y = $FF:F759,X + $00 + C` (the first sum takes the ASL's carry, the rest
// the CPY's clear one), X += 4, Y += 2.
void CtMenuExchWaveTick(uint8_t* m, const uint8_t* rom, long romLen) {
  if (!m || !rom || romLen < ROM_EXCHANGE_WAVE_TBL + 0x7F) return;
  m[MR_FORM_WAVE_PHASE]++; m[MR_FORM_WAVE_TICK]++;                                        // 3FF719-3FF71C
  if (!(m[MR_FORM_WAVE_TICK] & 3)) { m[MR_BG3_HOFS]++; m[MR_BG3_VOFS]--; m[MR_FORM_WAVE_PHASE] -= 2; }   // 3FF71F-3FF72F
  int base = m[MR_BG3_HOFS] | (m[MR_BG3_HOFS + 1] << 8);                         // 3FF734-3FF737
  int w = m[MR_FORM_WAVE_PHASE] | (m[MR_FORM_WAVE_TICK] << 8), c = (w >> 15) & 1;         // 3FF739-3FF73C ASL A
  int x = (w << 1) & 0x3E, y = m[MR_ZERO_WORD] | (m[MR_ZERO_WORD + 1] << 8);       // 3FF73D-3FF741
  while (y < 0x20) {                                               // 3FF743-3FF755
    int v = (CtRomByte(rom, 0x400000L, (long)(ROM_EXCHANGE_WAVE_TBL + x)) | (CtRomByte(rom, 0x400000L, (long)(ROM_EXCHANGE_WAVE_TBL + 1 + x)) << 8)) + base + c;
    m[MR_FORM_WAVE_HOFS + y] = (uint8_t)v; m[MR_FORM_WAVE_HOFS + 1 + y] = (uint8_t)(v >> 8);
    c = 0; x += 4; y += 2;
  }
}
// The table the picture reads: the HDMA reads $9240 while the frame is drawn, after this frame's main thread has
// stepped the task; the rest of the picture is what its NMI uploaded. So BG3's HOFS comes from the step the next frame
// makes when one is due (`due`, from field_menu.c's schedule of the task). menu2_form_screen.md.
static void mExchWaveTable(const uint8_t* m, const uint8_t* rom, long romLen, int due, uint8_t* out) {
  memcpy(out, m + MR_FORM_WAVE_HOFS, 32);
  if (!due || !rom || romLen < ROM_EXCHANGE_WAVE_TBL + 0x7F) return;
  uint8_t f10 = (uint8_t)(m[MR_FORM_WAVE_PHASE] + 1), f11 = (uint8_t)(m[MR_FORM_WAVE_TICK] + 1), d0c = m[MR_BG3_HOFS];   // FF/F716 on copies
  if (!(f11 & 3)) { d0c++; f10 -= 2; }
  int base = d0c | (m[MR_BG3_HOFS + 1] << 8), w = f10 | (f11 << 8), c = (w >> 15) & 1;
  int x = (w << 1) & 0x3E, y = m[MR_ZERO_WORD] | (m[MR_ZERO_WORD + 1] << 8);
  while (y < 0x20) {
    int v = (CtRomByte(rom, 0x400000L, (long)(ROM_EXCHANGE_WAVE_TBL + x)) | (CtRomByte(rom, 0x400000L, (long)(ROM_EXCHANGE_WAVE_TBL + 1 + x)) << 8)) + base + c;
    out[y] = (uint8_t)v; out[y + 1] = (uint8_t)(v >> 8);
    c = 0; x += 4; y += 2;
  }
}
// C2/C9AE, the re-drive when the landed entry is not selectable: a Left/Right press hops to the other column when the
// side it is on has nobody selectable (`$0F0B` / `$0F0C` = 0); otherwise the graph is walked once more along Up (bit 3
// of $5A) or Down (anything else, Left/Right included): C2/C9CD-C9E0.
static void mExchRedrive(uint8_t* m) {
  if (m[0x5A] & 0x03) {                                            // 2C9AE-2C9B2
    if (m[0x54] < 3) { if (!m[MR_FORM_FREE_ACTIVE_COUNT]) { m[0x54] = (uint8_t)(m[0x54] + 3); return; } }   // 2C9B4-2C9CA
    else             { if (!m[MR_FORM_RESERVE_COUNT]) { m[0x54] = (uint8_t)(m[0x54] - 3); return; } }   // 2C9C3-2C9CA
  }
  int c = m[0x54] & 0x0F; if (c > 6) c = 6;                        // 2C9CD JSR C2/EA27: X = cell * 6
  uint8_t v = (m[0x5A] & 0x08) ? m[MR_NAV_NODE + 2 + c * 6] : m[MR_NAV_NODE + 3 + c * 6];   // 2C9D2-2C9E0
  m[0x54] = (uint8_t)(v & 0x0F);
}
// C2/E9E2 + C2/C805, one call per input frame: `dir` = the auto-repeat byte $F5 (bit 0 R, 1 L, 2 D, 3 U). E9E2 moves
// $54 over the graph ($81 = the old cell; a neighbour with bit 7 sets $5A bit 7); C805 scrolls the reserves (C2/C85B),
// re-drives while the entry is locked or empty (C2/C819, C2/C9AE) and sets $0F0D, $7F, $56. Returns 1 when the cursor
// moved. menu2_form_screen.md.
int CtMenuExchMove(uint8_t* m, int dir) {
  if (!m) return 0;
  m[0x81] = m[0x54];                                               // 2E9E5
  m[MR_NAV_DIR] = 0x80;                                                // 2E9E9
  m[0x5A] = (uint8_t)(dir & 0x0F);                                 // 2E9F0 LDA $F5 / STA $5A
  int x = 0;
  while (x < 4 && !((dir >> x) & 1)) x++;                          // 2E9F4-2E9FA
  if (x < 4 && !m[MR_NAV_FREEZE]) {                                       // 2E9FE-2EA04
    m[MR_NAV_DIR] = (uint8_t)x;
    int c = m[0x54] & 0x0F; if (c > 6) c = 6;
    m[0x55] = m[0x54];                                             // 2EA0C
    static const int off[4] = { 5, 4, 3, 2 };                      // 2EA1F: EA45 R, EA40 L, EA3B D, EA36 U
    uint8_t v = m[MR_NAV_NODE + c * 6 + off[x]];
    m[0x54] = v;                                                   // 2EA48
    if (v & 0x80) { m[0x5A] |= 0x80; m[0x54] &= 0x7F; }            // 2EA4A-2EA50
  }
  m[MR_NAV_FREEZE] = 0;                                                   // 2EA1A
  CtMenuExchValidate(m);
  return m[0x81] != m[0x54];
}
// C2/C805 alone: what the screen's build (C2/CAF3) runs on the entry cell, with no move before it.
void CtMenuExchValidate(uint8_t* m) {
  if (!m) return;
  m[MR_PIN_HAND_Y_OFS] = 0;                                                   // 2C808
  if (m[MR_FORM_RESERVE_COUNT] >= 5 && (m[0x5A] & 0x80)) {                        // 2C80B-2C816: C2/C85B
    if (m[0x5A] & 0x08) {                                          //   Up off the top of the reserve column
      m[0x54] = 3;
      if (m[MR_SCREEN_SCROLL]) { m[MR_SCREEN_SCROLL]--; m[MR_PIN_HAND_Y_OFS] = 0xD0; }                //   (C2/C8BA's redraw is the picture's)
    } else {                                                       //   Down off its bottom
      int lim = m[MR_FORM_RESERVE_COUNT] - 3;
      m[0x54] = 6;
      if (m[MR_SCREEN_SCROLL] + 1 < lim) { m[MR_SCREEN_SCROLL]++; m[MR_PIN_HAND_Y_OFS] = 0x30; }
    }
  }
  uint8_t e;
  for (int guard = 0; ; guard++) {                                 // 2C819-2C83B
    if (!(m[MR_FORM_FREE_ACTIVE_COUNT] | m[MR_FORM_RESERVE_COUNT])) { m[0x54] = 0; e = 0x40; break; }
    int k = m[0x54] < 3 ? m[0x54] : m[0x54] + m[MR_SCREEN_SCROLL];
    e = (k < 9) ? m[MR_FORM_PANEL + k] : 0x80;
    if (!(e & 0xC0) || guard > 16) break;
    mExchRedrive(m);
  }
  m[MR_FORM_CURSOR_ENTRY] = e;                                                   // 2C83D
  m[MR_HDMAEN_SHADOW] &= (uint8_t)~0x04;                                     // 2C843 TRB $0D13
  m[0x56] = 0; m[MR_SCREEN_CELL] = m[0x54];                                  // 2C848-2C84C
  if (m[0x54] >= 3) m[0x56] = 1;                                   // 2C84E-2C852
}
// C2/C674 (screen 7's A, C2/C7F7: refused while $0F0D carries the lock bit): the first pick. $0DA8 = the scroll, $54 =
// $0D9C = $7F, $0F00 = $0F0D. Returns 0 when refused (no blip: C2/C7FA's BVS goes straight to the RTS).
int CtMenuExchPick(uint8_t* m) {
  if (!m || (m[MR_FORM_CURSOR_ENTRY] & 0x40)) return 0;                          // 2C7F7 BIT $0F0D / BVS
  m[MR_FORM_PICK_SCROLL] = m[MR_SCREEN_SCROLL];                                             // 2C677
  m[0x54] = m[MR_SCREEN_CELL]; m[MR_PIN_HAND_CELL] = m[MR_SCREEN_CELL];                          // 2C67C-2C680
  m[MR_FORM_PICK_FIRST] = m[MR_FORM_CURSOR_ENTRY];                                           // 2C6A8-2C6AB
  return 1;
}
// C2/C6D0 + C2/C6DE-C70A (the second-pick substate, C2/C6B9, shared with the Form screen): A on a selectable entry
// stores it in $0F01 and runs the swap C2/C70C over $2980..$2988 (then C2/816A, C2/CD2B -- the roster rebuilt from the
// new party -- and the panels' redraw); A on a locked one, or B, cancels. Either way the picks go back to FF and the
// cursor to $7F. Returns 1 when the swap ran.
int CtMenuExchSecond(uint8_t* m, const uint8_t* glb, int a) {
  if (!m) return 0;
  int swapped = 0;
  if (a && !(m[MR_FORM_CURSOR_ENTRY] & 0x40)) {                                  // 2C6D0 BIT $0F0D / BVS ->2C6DE
    m[MR_FORM_PICK_SECOND] = m[MR_FORM_CURSOR_ENTRY];                                         // 2C6D5
    int i = m[MR_FORM_PICK_FIRST] & 0x3F, j = m[MR_FORM_PICK_SECOND] & 0x3F;
    CtMenuFormSwap(m, i, j);                                       // 2C70F-2C722
    CtMenuRosterLists(m);                                          // 2C725 JSR C2/816A
    CtMenuExchRoster(m, glb);                                      // 2C77C JSR C2/CD2B
    swapped = 1;
  }
  m[0x54] = m[MR_SCREEN_CELL];                                               // 2C6E1
  m[MR_FORM_PICK_FIRST] = 0xFF; m[MR_FORM_PICK_SECOND] = 0xFF;                              // 2C6EA-2C6EF
  return swapped;
}

// One panel of either screen: C2/CD2B's entry `e` (bit 7 empty, bit 6 locked, else the roster slot).
static void mFormMemberFill(const uint8_t* mem, uint8_t e, CtFrameFormMember* o) {
  o->dim = (e & 0xC0) != 0;                                           // 2CC7B AND #00C0
  if (!(e & 0x80) && mPanelFill(mem, e & 0x3F, &o->panel)) o->pose = CtMenuSprShown(o->panel.charId);
}
// Screen $07's picture as its widgets (menu_form_pic.c draws them), from the menu's WRAM: the state is described in
// menu.h, the part in frame.h. menu2_form_screen.md; tools/menu_exchange_pic_cmp.py compares it with the oracle's.
void CtMenuExchFill(const CtMenuHost* h, const CtMenuExchState* s, CtFrameExchMenu* f) {
  memset(f, 0, sizeof *f);
  if (h) f->windows = h->windows;
  if (h && h->weapons) f->weapons = *h->weapons;
  if (!h || !h->mem) return;
  const uint8_t* m = h->mem;
  for (int r = 0; r < 3; r++) mFormMemberFill(m, m[MR_FORM_PANEL + r], &f->active[r]);
  for (int k = 0; k < 4 && m[MR_SCREEN_SCROLL] + k < 6; k++) {                    // the reserves from the scroll, never dim
    mFormMemberFill(m, m[MR_FORM_PANEL + 3 + m[MR_SCREEN_SCROLL] + k], &f->reserve[k]);
    f->reserve[k].dim = 0;
  }
  // The hand: the graph's (x, y), H-flipped on the reserve column ($56 != 0: C2/E964-E977 `LDA #40 / TSB $0773`). The
  // picked cell's second hand keeps the word of the pick (C2/8A31 -> $0DA1, C2/8A8B -> $0776).
  if (m[MR_FORM_PICK_FIRST] != 0xFF && s->pickBlink) {
    int pc = m[MR_PIN_HAND_CELL] & 0x0F; if (pc > 6) pc = 6;
    f->picked = (CtFrameHand){ 1, m[MR_NAV_NODE + pc * 6] + 2, m[MR_NAV_NODE + 1 + pc * 6] - 1 };
    f->pickedFlip = pc >= 3;
  }
  int c = m[0x54] & 0x0F; if (c > 6) c = 6;
  f->nav = (CtFrameHand){ 1, m[MR_NAV_NODE + c * 6], m[MR_NAV_NODE + 1 + c * 6] };
  f->navFlip = m[0x56] != 0;
  f->figure = s->figure;
  // BG3, the wave (CtMenuExchWaveInit / Tick): its map $7E:4E00 (32 x 32, VRAM $6800), its 2bpp characters $7E:B000
  // (VRAM $7000), CGRAM from $7E:9480; line y at VOFS $0D0E and HOFS $9240[y & 15] (the HDMA's table: the next
  // main-thread step's).
  if (m[MR_BG3_VOFS] | m[MR_BG3_VOFS + 1]) {
    f->wave = 1;
    f->waveV = (m[MR_BG3_VOFS] | (m[MR_BG3_VOFS + 1] << 8)) & 0x3FF;
    uint8_t tbl[32]; mExchWaveTable(m, h->rom, h->romLen, s->waveNext, tbl);
    for (int y = 0; y < 16; y++) f->waveH[y] = (tbl[2 * y] | (tbl[2 * y + 1] << 8)) & 0x3FF;
    memcpy(f->waveMap, m + MR_BG3_MAP_BUF, sizeof f->waveMap);
    memcpy(f->waveChr, m + MR_FORM_WAVE_CHR, sizeof f->waveChr);
    for (int i = 0; i < 32; i++)
      f->wavePal[i >> 2][i & 3] = (uint16_t)(m[MR_CGRAM_SHADOW + i * 2] | (m[MR_CGRAM_SHADOW + 1 + i * 2] << 8));
  }
  // BG1, the prompt's text (CtMenuExchPrompt): the map buffer's cells (6..13, 21..24), those C2/FBB4 lays (the init
  // cleared the rest), and the strip $7E:5E00.
  for (int r = 0; r < 4; r++)
    for (int k = 0; k < 8; k++) {
      int a = MR_BG1_MAP_BUF + ((21 + r) * 32 + 6 + k) * 2;
      f->promptCell[r][k] = (uint16_t)(m[a] | (m[a + 1] << 8));
    }
  memcpy(f->promptChr, m + MR_VWF_STRIP_BUF, sizeof f->promptChr);
  f->promptId = f->promptCell[0][0] ? m[BR_MSG_ID] : 0;
}

// The Form screen as its widgets: the ribbon's preview (opt 4) is the same part with no hand. C2/CC4F dims the rows
// whose $0F02,X entry is locked (bit 6) or empty (bit 7), on the ribbon too (C2/CA3F runs it); the array is compacted
// (C2/CD2B), so row r shows roster slot pan[r] & 0x3F. menu2_form_screen.md.
void CtMenuFormFill(const CtMenuHost* h, const CtMenuFormState* s, CtFrameFormMenu* f) {
  memset(f, 0, sizeof *f);
  if (h) f->windows = h->windows;
  if (h && h->weapons) f->weapons = *h->weapons;
  if (!h) return;
  uint8_t pan[9];
  CtMenuFormPanels(h->mem, h->glb, pan);
  f->preview = s->preview;
  for (int r = 0; r < 3; r++) mFormMemberFill(h->mem, pan[r], &f->member[r]);
  // The picked member gets a second hand as well as its sprite pose (anim 0x0B, C2/C973): OAM slot 29 at (+2, -1) from
  // the nav hand, its staging word $7E:0774 alternating with the parked 00E0 every four frames in step with $7E:0DA0
  // (the counter the Item screen's pinned hand uses). Visible on the $0DA0 == 0 half (C2:8A8B places it, C2:E942 parks
  // it).
  if (s->picked >= 0 && s->picked < 3 && s->pickBlink) f->picked = (CtFrameHand){ 1, 56 + 2, 35 + s->picked * 48 - 1 };
  // The anchor is the nav record: the three party cells of $7E:9380 are (0x38, 0x23), (0x38, 0x53), (0x38, 0x83) =
  // (56, 35 + 48*r), the x from C2/CB18 (`LDA #38 / STA $9380 / STA $9386 / STA $938C`). The table is built at run
  // time (the four reserve cells at x = 0xE8 carry roster-dependent neighbours), so the port does not bake it.
  if (s->cursor >= 0 && s->cursor < 3) f->nav = (CtFrameHand){ 1, 56, 35 + s->cursor * 48 };
}

// The bottom-bar VWF run, defined with the Config screen below (both bars go through C2/F943's renderer); the Tech bar
// is the first caller in file order.
// (the Tech screen (menu screen 3): menu_tech.c)

