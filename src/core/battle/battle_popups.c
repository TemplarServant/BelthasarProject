// battle_popups.c - the numbers over the combatants.
#include "battle_ram.h"
#include "romview.h"
#include "battle_core_priv.h"

// The target's popup origin: the combatant's live position (C1/5B4D-5B6E reads $1D0C/$1D23 for every combatant) less
// 15 lines. The GATO / Crono constants (P1.3) are only the fallback when there is no staged record.
static void battlePopupOrigin(const CtBattleHost* h, int tgt, int* cx, int* ry) {
  const uint8_t* s = h->mem;
  if (!battleIsPc(tgt)) {
    // Enemy target: the number centres on the enemy's sprite (battle_stance.md addendum 8: the formation foot =
    // 16*rel + fine from the staged slot record $29BF + 12*slot): centerX = footX, restY = footY - 15. slot = tgt - 3.
    int slot = tgt - 3;
    const uint8_t* r = (slot >= 0 && slot < 8) ? (s + BR_ENEMY_STAGE_REC + slot * 12) : NULL;
    // The live position (battle_enemy_move_target.md sec. A), so a hit on a walking enemy centres where it is; at rest
    // mvLiveX/Y is the foot, and battleMoveInit has always run by the time a popup can spawn.
    if (r && r[6] == 0 && h->mvInited) { *cx = BT_LIVEX(h, tgt); *ry = BT_LIVEY(h, tgt) - 15; }
    else if (r && r[6] == 0)           { *cx = 16 * r[0] + r[2]; *ry = 16 * r[1] + r[3] - 15; }  // pre-init fallback
    else                               { *cx = CT_FX_GATO_CX;    *ry = CT_FX_GATO_RY; }         // no staged rec
  } else {
    // PC target (battle_entry_camera.md D.2): the same rule on the PC's staged foot ($29B0 + 5*seat; tgt is the seat),
    // then its live position once the movers run: C1/5B4D-5B6E takes the origin from `LDA $1D0C,Y / STA $94 /
    // LDA $1D23,Y / STA $95` for every combatant alike, so a pushed PC's number rises where it now stands. (The ROM
    // also adds $9708/$9713 when $A003,Y is set; this does not.)
    const uint8_t* r = (tgt >= 0 && tgt < 3) ? (s + BR_PC_STAGE_REC + tgt * 5) : NULL;
    if (r && h->mvInited) { *cx = BT_LIVEX(h, tgt); *ry = BT_LIVEY(h, tgt) - 15; }
    else if (r) { *cx = 16 * r[0] + r[2]; *ry = 16 * r[1] + r[3] - 15; }
    else        { *cx = CT_FX_CRONO_CX;   *ry = CT_FX_CRONO_RY; }   // invalid seat (never hit in practice) -> fallback
  }
  // C1/5B4D `LDA $A003,Y / BNE`: a combatant whose graphics record flags it (bit 5 of E4/F604's byte, CC/EB95 -- only
  // an enemy's loader sets it) takes its origin at `$1D0C + $9708` / `$1D23 + $9713` (C1/5B5E-5B6E, 8-bit adds): the
  // Juggler's number stands 32 lines above its foot (E0). MEASURED, playthrough leg 94 f9561: `$A00A` 01, `$971A` E0.
  if (h->mvInited && tgt >= 0 && tgt < 11 && s[BR_POPUP_AT_CURSOR_OFFSET + tgt]) {
    *cx = (BT_LIVEX(h, tgt) + s[BR_CURSOR_OFFSET_X + tgt]) & 0xFF;
    *ry = ((BT_LIVEY(h, tgt) + s[BR_CURSOR_OFFSET_Y + tgt]) & 0xFF) - 15;
  }
}
// The rise, from the ROM: the popup animator CF/E781 adds one step a frame to every combatant's digit row,
// D1/5E10[$A3D2] or D1/5E49[$A3D2] while its `$A0DC` is set (CF/E794), until D1/5E10's 0x80 terminator (CF/E78A).
// `restY` is the first curve's rest (the birth Y minus its net 15); only CC/F06B's `STZ $A0DC,X` (CC/F097) clears the
// flag. battle_asc_inert_ops.md; battle_actionfx.md P1.4.
static int battlePopupStep(const CtBattleHost* h, int cmb, int i) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || rl < ROM_POPUP_RISE_ALT + 0x40 || i < 0 || i >= 0x39 || CtRomByte(rom, 0x400000L, (long)(ROM_POPUP_RISE + i)) == 0x80) return 0;
  int row2 = cmb >= 0 && cmb < 11 && h->mem[BR_POPUP_ALT_CURVE + cmb];
  return (int8_t)(row2 ? CtRomByte(rom, 0x400000L, (long)((int)ROM_POPUP_RISE_ALT + i)) : CtRomByte(rom, 0x400000L, (long)(ROM_POPUP_RISE + i)));
}
// A number's life: CF/E781 steps the curve until D1/5E10's 0x80, where CF/E7D3 `STZ $AC5A` ends op 50's wait (C1/5CE0)
// and with it the numbers -- the terminator's index (56) plus the birth frame.
int battlePopupLife(void) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int i = 0;
  while (i < 0x39 && CtRomByte(rom, 0x400000L, (long)(ROM_POPUP_RISE + i)) != 0x80) i++;
  return i + 1;
}
void battlePopupRise(CtBattleHost* h, CtFxPopup* p, int cmb) {
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || rl < ROM_POPUP_RISE_ALT + 0x40) { p->rise = 0; return; }
  if (p->age == 0) {                                            // the birth offset: the first curve's net rise, negated
    p->rise = 0;
    for (int i = 0; i < 0x39 && CtRomByte(rom, 0x400000L, (long)(ROM_POPUP_RISE + i)) != 0x80; i++) p->rise -= (int8_t)CtRomByte(rom, 0x400000L, (long)(ROM_POPUP_RISE + i));
  }
  p->rise += battlePopupStep(h, cmb, p->age);
}
static void battleSpawnPopup(CtBattleHost* h, int tgt, int value, int kind, int romKind) {
  int cx, ry; battlePopupOrigin(h, tgt, &cx, &ry);
  if (tgt < 0 || tgt >= CT_BATTLE_FX_POOL) return;              // the combatant's own record ($AD9C + 4 * idx): a
  int slot = tgt;                                                //   second number on it replaces the first
  h->popups[slot].active = 1; h->popups[slot].value = value; h->popups[slot].kind = kind;  // kind 1 = "MISS"
  h->popups[slot].romKind = romKind;                           // $AD9E: 1 HP-restore / 2 MP-restore / 3 damage / 5 miss
  h->popups[slot].centerX = cx; h->popups[slot].restY = ry; h->popups[slot].age = 0;
  battlePopupRise(h, &h->popups[slot], slot);                  // after C1/5BA1's $A0DC store (battleSpawnActionPopups)
}
// C1/5B4D-5CBD, the row ShowDamage's second visit lays in WRAM for combatant c (kind = `$AD9E,X` non-zero, value =
// `$AD9C,X`): the origin `$94/$95` = the foot `$1D0C/$1D23,Y` (+ `$9708/$9713,Y` with `$A003,Y`, C1/5B4D-5B6E); the
// digits `$949C-$949F` = CC:F90D[thousands / hundreds / tens / units] of the value (CF/FDAD), or MISS = 90 90 9A 9B
// with two blanks (C1/5B7E-5B95); the attribute `$8C` 31, 39 for kinds 1 and 2 (C1/5B49, C1/5B9D-5BAF); the blanks =
// the leading 90s of `$949C-$949E` (C1/5BBF-5BDA), the X offsets CC:F5C4[blanks * 4 + k]; then each digit k but a
// leading 90 (the units always) is the entry `$922D + 16c + 4k` = (X + offset, Y, digit, attr) and clears its two
// bits of `$84` = 55 (C1/5BFF-5CAB); `$92DD,Y` = `$84`, `$A3D4,Y` = 1 (C1/5CB3-5CBA). The compose copies the row while
// `$A3D1` and `$A3D4,X` are set (CF/EE9F); the animator CF/E781 moves its Y bytes. The painter draws h->popups.
static void battleShowRowPut(CtBattleHost* h, int c, int kind, int value) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom || c < 0 || c >= 11) return;
  int ox = s[BR_FOOT_X + c], oy = s[BR_FOOT_Y + c];                                  // C1/5B52-5B5A
  if (s[BR_POPUP_AT_CURSOR_OFFSET + c]) { ox = (ox + s[BR_CURSOR_OFFSET_X + c]) & 0xFF; oy = (oy + s[BR_CURSOR_OFFSET_Y + c]) & 0xFF; }   // C1/5B5E-5B6E
  uint8_t d[4], attr = 0x31; int blanks;                                            // C1/5B49
  if (kind == 5) { d[0] = d[1] = 0x90; d[2] = 0x9A; d[3] = 0x9B; blanks = 2; }      // C1/5B7E-5B95
  else {
    if (kind == 1 || kind == 2) attr = 0x39;                                        // C1/5B9D-5BAF
    int v = value & 0xFFFF, q[4];
    q[0] = v / 1000; v %= 1000; q[1] = v / 100; v %= 100; q[2] = v / 10; q[3] = v % 10;   // CF/FDAD-FDFA
    for (int k = 0; k < 4; k++) d[k] = CtRomByte(rom, 0x400000L, ROM_POPUP_DIGIT_TILES + q[k]);  // CF/FDFF-FE1B
    blanks = d[0] != 0x90 ? 0 : d[1] != 0x90 ? 1 : d[2] != 0x90 ? 2 : 3;            // C1/5BBF-5BDA
  }
  uint8_t hb = 0x55; int lead = 1;                                                  // C1/5BF9
  for (int k = 0; k < 4; k++) {
    if (k < 3 && lead && d[k] == 0x90) continue;                                    // C1/5BFF-5C6B
    lead = 0;
    int e = BR_POPUP_OAM + 16 * c + 4 * k;
    s[e] = (uint8_t)(ox + CtRomByte(rom, 0x400000L, ROM_POPUP_DIGIT_X + blanks * 4 + k));    // C1/5C0C-5C11 (CC:F5C4)
    s[e + 1] = (uint8_t)oy; s[e + 2] = d[k]; s[e + 3] = attr;                       // C1/5C14-5C1B
    hb &= (uint8_t)~(3 << (2 * k));                                                 // C1/5C1E-5C22 ...
  }
  s[BR_POPUP_OAM_HIGH + c] = hb;                                                    // C1/5CB3-5CB5
  s[BR_POPUP_ROW_ON + c] = 1;                                                       // C1/5CB8-5CBA
}
// ...for every combatant of the op's record set (CC/F829[set], C1/5B3B-5B41; the X cursor `$82` steps 16 a combatant
// with or without a kind, C1/5CBF). Op 50's own (battle_script.c), not the span fallback's numbers.
void battleShowRowsPut(CtBattleHost* h, int set) {
  static const uint8_t setOff[4] = { 0x00, 0x2C, 0x58, 0x84 };                // CC/F829
  if (set < 0 || set > 3) return;
  for (int c = 0; c < 11; c++) {
    int x = 0xAD9C + setOff[set] + c * 4, kind = h->mem[x + 2];
    if (kind) battleShowRowPut(h, c, kind, h->mem[x] | (h->mem[x + 1] << 8));  // C1/5B72-5B77
  }
}
// The action's ShowDamage numbers -- one per combatant the effect staged a kind for ($AD9E,X), which is what op 0x50
// (C1/5ADB) draws on its second visit (C1/5B49-5CD4 walks all eleven). Shared by the interpreter's op 0x50 and the
// span-derived fallback below, so the two never disagree about what is shown.
void battleSpawnActionPopups(CtBattleHost* h, int set) {
    h->popupSpawned = 1;
    // C1/5B3B-5CD4, ShowDamage's second visit: one number per nonzero kind in the records of the op's set (CC/F829[set],
    // battleShowRecordPut) -- 5 = "MISS" (C1/5B7A, battle_miss_evade.md sec. 2), 1 and 2 = the restores in OAM attr 0x39
    // (C1/5B9D-5BAF), 3 = damage in attr 0x31; every kind but 1/3/5 sets $A0DC,Y (C1/5BA1). battle_asc_inert_ops.md.
    uint8_t* s = h->mem;
    static const uint8_t setOff[6] = { 0x00, 0x2C, 0x58, 0x84, 0xB0, 0xDC };   // CC/F829
    if (set < 0 || set > 3) return;                                            // 4/5 lie past FD/ACEE's 0xB0 bytes
    for (int c = 0; c < 11; c++) {
      int x = 0xAD9C + setOff[set] + c * 4, kind = s[x + 2];
      if (!kind) continue;                                                     // C1/5B72-5B77
      if (kind == 5) { battleSpawnPopup(h, c, 0, 1, 5); h->missPopupSpawned = 1; continue; }
      if (kind != 3 && kind != 1) s[BR_POPUP_ALT_CURVE + c] = 1;                           // C1/5BA1-5BA3
      battleSpawnPopup(h, c, s[x] | (s[x + 1] << 8), 0, kind);
    }
}
// CF/E781, the popup animator: the IRQ chain's, every frame an action is up (CF/E74B `LDA $A013 / BEQ`), ahead of the
// script. While `$AC5A`: each row's step `$A0E7,Y` (D1/5E49 where `$A0DC,Y` is set, else D1/5E10) is added to its
// four OAM Y bytes `$922E + 16 * cmb + 4k`, to the 0x80 terminator (CF/E7D3 `STZ $AC5A`). The numbers the port draws
// (`popups`) take the same steps (battlePopupRise). battle_asc_inert_ops.md.
void battlePopupAnimator(CtBattleHost* h) {
  uint8_t* s = h->mem;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!s[BR_POPUP_ANIM_RUNNING]) return;                                                      // CF/E781-E784
  int x = s[BR_POPUP_ANIM_STEP];
  if (!rom || rl < ROM_POPUP_RISE_ALT + 0x100) {                                        // no ROM: end with the pool's numbers
    int live = 0;
    for (int i = 0; i < CT_BATTLE_FX_POOL; i++) if (h->popups[i].active) { live = 1; break; }
    if (!live) s[BR_POPUP_ANIM_RUNNING] = 0;
    return;
  }
  if (CtRomByte(rom, 0x400000L, (long)(ROM_POPUP_RISE + x)) == 0x80) { s[BR_POPUP_ANIM_RUNNING] = 0; return; }                    // CF/E78A-E790 -> CF/E7D3
  for (int y = 0; y < 11; y++) s[BR_POPUP_RISE_STEP + y] = s[BR_POPUP_ALT_CURVE + y] ? CtRomByte(rom, 0x400000L, (long)((int)ROM_POPUP_RISE_ALT + x)) : CtRomByte(rom, 0x400000L, (long)(ROM_POPUP_RISE + x));   // CF/E792-E7AD
  s[BR_POPUP_ANIM_STEP]++;                                                                 // CF/E7AF
  for (int y = 0; y < 11; y++)                                                 // CF/E7B2-E7CF
    for (int k = 0; k < 4; k++) s[BR_POPUP_OAM + 1 + 16 * y + 4 * k] = (uint8_t)(s[BR_POPUP_OAM + 1 + 16 * y + 4 * k] + s[BR_POPUP_RISE_STEP + y]);
}
