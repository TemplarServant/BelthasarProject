// battle_script_anim.c - what a script animates: the combatants' poses, the trail, the flash, the effect objects, the
// palettes' cycles.
#include <stdlib.h>
#include <string.h>
#include "battle_ram.h"
#include "romview.h"
#include "battle_script_priv.h"

// ---- Pose engine (C1/423A + C1/424C; disasm/notes/battle_enemy_anim_script.md) ----
// The playAnim opcodes only arm per-combatant state. C1/423A counts every entry's dwell $A12F down; C1/424C advances
// one combatant a call (round-robin cursor $A21F, mode $A124, cursor $A13A, hold $A150) and publishes through C1/1C4A
// unless `$A028` or `$A012` is set. `$A012` is a countdown (2 on every publish, C1/430C), so at most one pose is
// published every other frame. A `03 aa` park re-visits until `$A124` reads 0 (C1/4D6F, C1/4E41).
static int battleAscAnimEntry(int id, int anim, int facing, int cursor, int* pose, int* dwell) {
  if (id < 0) {                                                 // id < 0 = a PC seat: charId = -1 - id.
    int ch = -1 - id;                                           //   Same anim*4 law, the PC pose tables
    int pw = CtBattlePcWinPose(ch, anim * 4, cursor, facing);   //   (anim_window_offset.md 2.4: the PC
    int dw = CtBattlePcWinDwell(ch, anim * 4, cursor);          //   window names are anim*4).
    if (dw < 0) return 0;
    *pose = (pw < 0) ? 0xFF : pw; *dwell = dw;
    return 1;
  }
  CtEnemyPoseStage st;
  if (!CtBattleEnemyPoseStage(id, &st)) return 0;
  if (anim < 0 || cursor < 0 || facing < 0 || facing > 3) return 0;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return 0;
  uint32_t a = ROM_BANK_E4 | ((uint32_t)st.ptrA & 0xFFFF);        // ptrA/ptrB live in bank E4
  uint32_t b = 0x240000u | ((uint32_t)st.ptrB & 0xFFFF);
  uint32_t oa = (uint32_t)(anim * 4 + facing * st.stride + cursor);   // C1/42F6: the facing term is on ptrA
  uint32_t ob = (uint32_t)(anim * 4 + cursor);                        // C1/42C9: ptrB has no facing term
  if ((long)(a + oa) >= rl || (long)(b + ob) >= rl) return 0;
  *pose = CtRomByte(rom, 0x400000L, (long)(a + oa)); *dwell = CtRomByte(rom, 0x400000L, (long)(b + ob));
  return 1;
}
// The arm shared by every playAnim op (C1/4D08 body tail, C1/4D5C-4D6C).
void battleAscPoseArm(CtBattleHost* h, int cmb, int anim, int mode) {
  // A PC combatant is armed here too: the engine services one combatant per pass, so the victim's `06 03` (on the
  // track bound to role 3) takes a publish slot from the attacker and shifts its animation. The published index is
  // also what battleStanceRender draws for any seat while the interpreter is armed (a PC physical, which arms none,
  // keeps battleSkeleton / battlePcAtkTick).
  if (cmb < 0 || cmb >= 11) return;
  h->ascPmAnim[cmb] = anim; h->ascPmMode[cmb] = mode;
  h->ascPmDwell[cmb] = 0; h->ascPmCur[cmb] = 0xFF;              // $A12F = 0, $A13A = $A214 = 0xFF
  if (getenv("CT_BATTLE_ASCTRACE"))
    fprintf(stderr, "ascposearm f%d cmb%d anim=%02X mode=%d\n", h->frames, cmb, anim, mode);
}
// $A012's two steps down (below). Both are the NMI's and the compose's, every frame, not the interpreter's: while no script
// runs (battleUploadService calls this with the interpreter off) a publish made on the action's last frame still ships.
// MEASURED, the rule's cartridge, playthrough leg 92 (the Flea's Magic): the Flea's pose 04 is published on the frame the
// action's last track ends; its tiles (VRAM words $0840-$09DF) are in two frames later and on every picture after it.
void battleAscPmBlockService(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  if (h->ascPmBlock == 1) {
    h->ascPmBlock = 0;
    // CF/E48D-E50C: `STZ $A012`, then the combatant `$9679` names (the last C1/42A8 or walk store) unless its published type
    // is 3 -- its two runs from the $A654 / $A680 / $A6AC tables into VRAM.
    int uc = s[BR_POSE_ARG_COMBATANT];
    if (g_ctBattleObjUploadHook && uc < 11 && s[BR_CELL_LAYOUT + uc] < 3) g_ctBattleObjUploadHook(s, -1, uc);
  }
  else if (!h->composeHeld && s[BR_ACTION_ACTIVE] && h->ascPmBlock == 2) h->ascPmBlock = 1;
}
// One frame of C1/423A + C1/424C.
void battleAscPoseTick(CtBattleHost* h) {
  const uint8_t* s = h->mem;
  // $A012's two steps down, once a frame each: CF/E481-E48D (the NMI's tail, 1 -> 0, no gate) and CF/E764-E775 (the
  // compose, 2 -> 1 only with `$A028` clear and `$A013` set). battle_enemy_anim_script.md.
  battleAscPmBlockService(h);
  for (int c = 0; c < 11; c++) if (h->ascPmDwell[c] > 0) h->ascPmDwell[c]--;   // C1/423C
  int x = h->ascPmRR % 11, found = -1;
  for (int n = 0; n < 11; n++) {                                                // C1/4250 scan
    if (h->ascPmMode[x] != 0 && h->ascPmDwell[x] == 0) { found = x; break; }
    x = (x + 1) % 11;
  }
  if (found < 0) return;
  if (s[BR_COMPOSE_HELD]) return;                                                        // C1/4269: $A028 gate (program op DE)
  if (h->ascPmBlock) return;                                                    // C1/426E: $A012 gate
  h->ascPmRR = (found + 1) % 11;                                                // C1/427E
  int cmb = found;
  h->mem[BR_POSE_ARG_COMBATANT] = (uint8_t)cmb;                                                // C1/42A6 LDA $80 / C1/42A8 STA $9679
  int id, facing;
  if (cmb < 3) {                                                                // a PC seat
    int ch = s[BR_PARTY_CHAR_ID + cmb];
    if (ch & 0x80) { h->ascPmMode[cmb] = 0; return; }                           // empty party slot
    id = -1 - ch; facing = BT_PCFACING(h, cmb) & 3;
  } else {
    // The pose tables are the combatant's own, laid at the staging (C1/4283-42C9: $96DB/$A214, $966E, $A2C8, the pointer
    // pair $A1FE,Y); nothing here reads the alive list $AF02 or the staged list $AF0D. So the tables are named by the id
    // the staging wrote into the slot's stat block (block+0, FD/B438), and only a slot no enemy was staged into stops
    // (its record `$29BF + 12k` +6, the renderer's own test). battle_enemy_anim_script.md.
    if (s[BR_ENEMY_STAGE_REC + (cmb - 3) * 12 + 6] != 0) { h->ascPmMode[cmb] = 0; return; }   // no enemy staged in the slot
    id = s[BR_ENEMY_BLOCK + (cmb - 3) * 0x80];
    facing = BT_ENFACING(h, cmb - 3) & 3;
  }
  h->ascPmCur[cmb] = (h->ascPmCur[cmb] + 1) & 0xFF;                             // C1/42B0
  if (h->ascPmHold[cmb] != 0) {                                                 // C1/42B8: the hold ops
    h->ascPmCur[cmb] = (h->ascPmHold[cmb] - 1) & 0xFF;
    h->ascPmMode[cmb] = 0;
  }
  for (int guard = 0; guard < 32; guard++) {                                    // C1/42C4
    int pose = 0, dwell = 0;
    if (!battleAscAnimEntry(id, h->ascPmAnim[cmb], facing, h->ascPmCur[cmb], &pose, &dwell)) {
      h->ascPmMode[cmb] = 0; return;                                            // unreadable -> stop, no guess
    }
    if (dwell == 0) {                                                           // C1/42D4: the terminator
      if (h->ascPmMode[cmb] == 2) { h->ascPmCur[cmb] = 0; continue; }           //   loop: wrap and retry
      h->ascPmMode[cmb] = 0; return;                                            //   one-shot: done
    }
    h->ascPmDwell[cmb] = dwell;                                                 // C1/42EE
    h->ascPmPose[cmb] = pose;                                                   // C1/4304 -> $967B
    if (cmb >= 0 && cmb < 3) gPcTileHeld[cmb] = -1;                             // (its own upload: CF/E481 on `$A012`)
    // C1/4307 JSR C1/1C4A with $9679 = cmb (C1/42A8): unless the published type $967C,X is 3, C1/1C5A STZ $9922,X and
    // C1/1C66 STA $9907,X -- the one displayed byte the idle walks publish into too, for an enemy as for a PC. So the
    // last pose an action published stays on screen after its script ends, until an idle walk replaces it.
    // The gather is the whole of it: the cells into the mirror and the cell offsets `$9F47` (C1/1F5F-1F73) as well -- the
    // action's poses move the cells the compose lays (battle_oam_build.md sec. 5, item 3).
    CtBattleCellGather(h->mem, cmb, pose, 1);
    h->ascPmBlock = 2;                                                          // C1/430C `LDA #02 / STA $A012`
    if (getenv("CT_BATTLE_ASCTRACE"))
      fprintf(stderr, "ascpose f%d cmb%d anim=%02X cur=%d pose=%02X dwell=%d\n",
              h->frames, cmb, h->ascPmAnim[cmb], h->ascPmCur[cmb], pose, dwell);
    return;
  }
}

// CF/ED18, the afterimage recorder (CF/E756, in the IRQ chain while `$A013`, after CF/EC78 and CF/ECC2): combatants 10..0
// with $A192 set count $AB72 down; at zero it reloads from $AB67 and the four history slots shift back one (x $AB93 ->
// $ABA9 -> $ABBF -> $ABD5, their high bytes $AC64 -> $AC7A -> $AC90 -> $ACA6; y $AB9E.. / $AC6F..), the newest = $1D0C +
// $A4A4 and $1D23 + $A4AF (signed: the high byte is FF when the offset is negative, plus the carry).
void battleTrailRecord(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!s[BR_ACTION_ACTIVE]) return;                                          // CF/E74B LDA $A013 / BEQ
  for (int x = 10; x >= 0; x--) {                                  // CF/ED18 LDX #000A ... CF/EDAF DEX / BMI
    if (!s[BR_AFTERIMAGE_ON + x]) continue;
    if (--s[BR_TRAIL_SHIFT_COUNT + x] != 0) continue;                            // CF/ED25 DEC $AB72,X / BEQ
    s[BR_TRAIL_SHIFT_COUNT + x] = s[BR_TRAIL_SHIFT_PERIOD + x];                                 // CF/ED2D-ED30
    s[BR_TRAIL_X + 66 + x] = s[BR_TRAIL_X + 44 + x]; s[BR_TRAIL_X + 44 + x] = s[BR_TRAIL_X + 22 + x]; s[BR_TRAIL_X + 22 + x] = s[BR_TRAIL_X + x];   // CF/ED33-ED42
    s[BR_TRAIL_X_HI + 66 + x] = s[BR_TRAIL_X_HI + 44 + x]; s[BR_TRAIL_X_HI + 44 + x] = s[BR_TRAIL_X_HI + 22 + x]; s[BR_TRAIL_X_HI + 22 + x] = s[BR_TRAIL_X_HI + x];   // CF/ED45-ED54
    { int o = s[BR_DRAW_OFFSET_X + x], v = s[BR_FOOT_X + x] + o;                // CF/ED57-ED6E
      s[BR_TRAIL_X_HI + x] = (uint8_t)(((o & 0x80) ? 0xFF : 0) + (v >> 8)); s[BR_TRAIL_X + x] = (uint8_t)v; }
    s[BR_TRAIL_Y + 66 + x] = s[BR_TRAIL_Y + 44 + x]; s[BR_TRAIL_Y + 44 + x] = s[BR_TRAIL_Y + 22 + x]; s[BR_TRAIL_Y + 22 + x] = s[BR_TRAIL_Y + x];   // CF/ED71-ED80
    s[BR_TRAIL_Y_HI + 66 + x] = s[BR_TRAIL_Y_HI + 44 + x]; s[BR_TRAIL_Y_HI + 44 + x] = s[BR_TRAIL_Y_HI + 22 + x]; s[BR_TRAIL_Y_HI + 22 + x] = s[BR_TRAIL_Y_HI + x];   // CF/ED83-ED92
    { int o = s[BR_DRAW_OFFSET_Y + x], v = s[BR_FOOT_Y + x] + o;                // CF/ED95-EDAC
      s[BR_TRAIL_Y_HI + x] = (uint8_t)(((o & 0x80) ? 0xFF : 0) + (v >> 8)); s[BR_TRAIL_Y + x] = (uint8_t)v; }
  }
}
// CF/E92C, the afterimage's draw, from the compose's combatant entry (CF/E909-E91E: `$A013` and the entry's `$A186,X`,
// X = cmb + $0C, i.e. $A192 + cmb; the entry is in the list while `$96E9,Y` = $96F5 + cmb, CF/E845): `DEC $AB88`, and at
// zero it reloads from $AB7D and puts the combatant's current cells down four more times (CF/E99C -> CF/EB94, OAM after
// the body's) at the history points, newest first. The compose (CF/E778) is the IRQ chain's, after the recorder
// (CF/E756) and before the main loop's script: an `A4` armed on frame N (count 1) is stepped first by N + 1's compose and
// drawn there. MEASURED on the rule's cartridge, attract fight 087 (the Ice Sword, `A4 05 03`; --monitor 7EAB88 --writer):
// the arm C1:6950 at f7471 leaves 01, CF:E939 reloads 03 at f7472, CF:E931 steps 02 / 01 on f7473 / f7474 -- the port,
// stepping after its script, had 03 on its arm frame. battle_oam_build.md sec. 5 item 9. The picture reads the verdict
// and the points of this compose (trailShown: published here, after the record, as it read them before).
void battleTrailCompose(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int c = 0; c < 11; c++) {
    h->trailCmp[c] = 0;
    if (!s[BR_ACTION_ACTIVE] || !s[BR_PRESENT + c] || !s[BR_AFTERIMAGE_ON + c]) continue;   // CF/E845, CF/E909-E91C
    if (--s[BR_TRAIL_DRAW_COUNT + c] != 0) continue;                            // CF/E92E DEC $AB7C,X / BNE
    s[BR_TRAIL_DRAW_COUNT + c] = s[BR_TRAIL_DRAW_PERIOD + c];                                 // CF/E933-E936
    static const int lo[4][2] = { { 0xAB93, 0xAB9E }, { 0xABA9, 0xABB4 }, { 0xABBF, 0xABCA }, { 0xABD5, 0xABE0 } };
    static const int hi[4][2] = { { 0xAC64, 0xAC6F }, { 0xAC7A, 0xAC85 }, { 0xAC90, 0xAC9B }, { 0xACA6, 0xACB1 } };
    for (int k = 0; k < 4; k++) {                                  // CF/E939-E998: $32/$33 low, $34/$35 high
      h->trailXCmp[c][k] = (int16_t)(s[lo[k][0] + c] | (s[hi[k][0] + c] << 8));
      h->trailYCmp[c][k] = (int16_t)(s[lo[k][1] + c] | (s[hi[k][1] + c] << 8));
    }
    h->trailCmp[c] = 1;
    if (getenv("CT_TRAILTRACE")) fprintf(stderr, "trail f%d cmb%d x %d %d %d %d y %d %d %d %d\n", h->frames, c, h->trailXCmp[c][0], h->trailXCmp[c][1], h->trailXCmp[c][2], h->trailXCmp[c][3], h->trailYCmp[c][0], h->trailYCmp[c][1], h->trailYCmp[c][2], h->trailYCmp[c][3]);
  }
  memcpy(h->trailShown, h->trailCmp, sizeof h->trailShown);
  memcpy(h->trailXShown, h->trailXCmp, sizeof h->trailXShown); memcpy(h->trailYShown, h->trailYCmp, sizeof h->trailYShown);
}
// C1/5DDC (op 69 past its operand, op 6C's ON arm): `$993C := 08` for the track's combatant (`$A014,t`, t < 4) or
// every entry of the `$A018` list; D1:4D90[k*24]'s twelve words into the live page at $2382, colours 13-15 := FFFF
// (C1/5E1D-5E51); for a lit arena part (`$99D2`, `$A08C,X`; C1/5DEA) the words repeat from word `$99D3` to $80
// (C1/5E58-5E7A). battle_hurt_flash_sync.md.
void battleAscFlashOn(CtBattleHost* h, int t, int k, const uint8_t* rom, long romLen) {
  uint8_t* m = h->mem;
  int bg = 0;
  for (int i = (t < 4) ? t : 4; i < 16; i++) {
    int c = battleAscRoleOf(h, i);
    if (c < 0) break;
    if (c < 11) {
      if ((t >= 4 || c >= 3) && m[BR_ARENA_KIND] && m[BR_ARENA_PART + c]) bg = 1;   // C1/5DEA-5DF8 / C1/5E09-5E13
      BT_OBJPAL(h, c) = 0x08;                                            // C1/5DFA / C1/5E15
    }
    if (t < 4) break;
  }
  long base = ROM_FLASH_COLOURS + (long)k * 24;                               // C1/5E1D-5E2B: X = k*8 + k*16
  for (int j = 0; j < 0x18 && base + j < romLen; j++) m[BR_CGRAM_LIVE + 386 + j] = CtRomByte(rom, 0x400000L, (long)(base + j));   // C1/5E32-5E3E
  for (int j = 0; j < 6; j++) m[BR_CGRAM_LIVE + 410 + j] = 0xFF;                   // C1/5E40-5E51
  if (bg)                                                             // C1/5E58-5E7A
    for (int y = m[BR_ARENA_CGRAM_FIRST] * 2, j = 0; y < 0x100; y += 2, j = (j + 2) % 24)
      if (base + j + 1 < romLen) { m[BR_CGRAM_LIVE + y] = CtRomByte(rom, 0x400000L, (long)(base + j)); m[BR_CGRAM_LIVE + 1 + y] = CtRomByte(rom, 0x400000L, (long)(base + j + 1)); }
}
// C1/5E8B (op 6A, op 6C's OFF arm and exit): `$993C := $9888` for the same combatants; on the track path an enemy that
// is part of the arena (`$99D2`) also gets the live page back from the base page, word `$99D3` up to word $80.
void battleAscFlashOff(CtBattleHost* h, int t) {
  uint8_t* m = h->mem;
  for (int i = (t < 4) ? t : 4; i < 16; i++) {
    int c = battleAscRoleOf(h, i);
    if (c < 0) break;
    if (c < 11) {
      BT_OBJPAL(h, c) = BT_OBJPALDEF(h, c);                                 // C1/5EA0-5EA3 / C1/5EA8-5EAB / C1/5ED1-5ED4
      if (t < 4 && c >= 3 && m[BR_ARENA_KIND])                               // C1/5E97-5E9E -> C1/5EB0-5EC2
        for (int y = m[BR_ARENA_CGRAM_FIRST] * 2; y < 0x100; y++) m[BR_CGRAM_LIVE + y] = m[BR_CGRAM_BASE + y];
    }
    if (t < 4) break;
  }
}
// ---- Effect objects' animation: C1/48EC's table, CC/F278's service, CC/F1E7's palette cycle ----
// C1/48EC, at the effect load (C1/4861, after CD/0018): `$A280 = $9885` (the tech's animation set in bank CE) and a
// walk of its 4-byte records fills the 16 animation starts `$A280[]` and the group lengths `$A2A0[]`. The record's end
// bits: battle_fx_sprites.md.
void battleFxAnimTableLoad(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int x = s[BR_ANIM_SET_PTR] | (s[BR_ANIM_SET_PTR + 1] << 8);                            // C1/48EC-48EF
  s[BR_FX_ANIM_START] = (uint8_t)x; s[BR_FX_ANIM_START + 1] = (uint8_t)(x >> 8);
  int cnt = 0, anim = 0;                                           // $80 / $82 (C1/48F2-48F6)
  for (int guard = 0; guard < 0x4000; guard++) {
    long r = 0x0E0000L + (x & 0xFFFF);
    int b = (r < rl ? CtRomByte(rom, 0x400000L, (long)(r)) : 0) & 0xE0;                          // C1/48F8-48FC
    if (!b) { x += 4; cnt++; continue; }                           // C1/493A
    if (!(b & 0x80)) {
      if (b & 0x40) {                                              // C1/490F-491F
        x += 4; cnt++;
        s[BR_FX_ANIM_GROUP_LEN + anim] = (uint8_t)cnt; cnt = 0;
        continue;
      }
      s[BR_FX_ANIM_GROUP_LEN + anim] = 0;                                        // C1/4906-490D
    }
    x += 4; anim++;                                                // C1/4921-4925
    if (anim == 0x10) break;                                       // C1/492B
    s[BR_FX_ANIM_START + anim * 2] = (uint8_t)x; s[BR_FX_ANIM_START + 1 + anim * 2] = (uint8_t)(x >> 8);   // C1/492F-4932
    cnt = 0;
    x += 4; cnt++;                                                 // C1/493A
  }
}
// C1/4DDF (ops 02/03/04-06/26 on an effect track, object o = $A2B6): the animation k's facing-group length and base,
// the mode (1 once, 2 loop) into $A1A8, the dwell 0, the cursor and $A2B8 to FF.
void battleFxObjArm(CtBattleHost* h, int o, int k, int mode) {
  uint8_t* s = h->mem;
  if (o < 0 || o >= 8) return;
  s[BR_FX_OBJ_ANIM_GROUP_LEN + o] = s[(BR_FX_ANIM_GROUP_LEN + k) & 0xFFFF];                         // C1/4DE2-4DE8
  s[BR_FX_OBJ_ANIM_BASE + o * 2] = s[(BR_FX_ANIM_START + k * 2) & 0xFFFF];                 // C1/4DF4-4DFD
  s[BR_FX_OBJ_ANIM_BASE + 1 + o * 2] = s[(BR_FX_ANIM_START + 1 + k * 2) & 0xFFFF];
  s[BR_FX_OBJ_ANIM_MODE + o] = (uint8_t)mode;                                   // C1/4E03
  s[BR_FX_OBJ_DWELL + o] = 0;                                               // C1/4E08
  s[BR_FX_OBJ_FRAME_CURSOR + o] = 0xFF; s[BR_FX_OBJ_FACING_LAST + o] = 0xFF;                      // C1/4E0C-4E10
}
// CC/F2A9: object o's next record, X = cursor*4 + facing * (groupLength*4) + base (CC/F365's product through
// $4202/$4203): the dwell into $A1B0, dx/dy into $A260/$A270; a latched object ($A1C8) stops at the cursor's wrap, an
// end record restarts a loop (mode 2) or switches the object off. battle_fx_sprites.md.
static void battleFxObjFrame(CtBattleHost* h, int o) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  int fac = s[BR_FX_OBJ_FACING + o];                                         // CC/F2AB-F2BB (both arms load $A230)
  int prod = fac * ((s[BR_FX_OBJ_ANIM_GROUP_LEN + o] << 2) & 0xFF);                  // CC/F2BD-F2C4 + CC/F365
  int cur = (s[BR_FX_OBJ_FRAME_CURSOR + o] + 1) & 0xFF;                            // CC/F2D3-F2D9
  if (!cur && s[BR_FX_OBJ_ONCE_LATCH + o]) s[BR_FX_OBJ_ANIM_MODE + o] = 0;                    // CC/F2DB-F2E0
  s[BR_FX_OBJ_FRAME_CURSOR + o] = (uint8_t)cur;                                    // CC/F2E4
  int x = (cur * 4 + prod + (s[BR_FX_OBJ_ANIM_BASE + o * 2] | (s[BR_FX_OBJ_ANIM_BASE + 1 + o * 2] << 8))) & 0xFFFF;   // CC/F2E7-F2F2
  long r = 0x0E0000L + x;
  if (r + 3 >= rl) return;
  int d3 = CtRomByte(rom, 0x400000L, (long)(r + 3)), one = 0, end = 0;                           // CC/F2F6-F304
  if (d3 & 0x80) { one = 1; d3 &= 0x7F; }
  s[BR_FX_OBJ_DWELL + o] = (uint8_t)d3;                                     // CC/F306
  s[BR_FX_OBJ_FRAME_DX + o * 2] = CtRomByte(rom, 0x400000L, (long)(r + 1)); s[BR_FX_OBJ_FRAME_DX + 1 + o * 2] = (CtRomByte(rom, 0x400000L, (long)(r + 1)) & 0x80) ? 0xFF : 0;   // CC/F30B-F319
  s[BR_FX_OBJ_FRAME_DY + o * 2] = CtRomByte(rom, 0x400000L, (long)(r + 2)); s[BR_FX_OBJ_FRAME_DY + 1 + o * 2] = (CtRomByte(rom, 0x400000L, (long)(r + 2)) & 0x80) ? 0xFF : 0;   // CC/F31C-F32A
  if (CtRomByte(rom, 0x400000L, (long)(r)) & 0xE0) {                                             // CC/F32F-F335
    if (s[BR_FX_OBJ_ANIM_MODE + o] != 2) { s[BR_FX_OBJ_ANIM_MODE + o] = 0; end = 0x80; }     // CC/F33E-F344
    else s[BR_FX_OBJ_FRAME_CURSOR + o] = 0xFF;                                     // CC/F348
  }
  int fr = (CtRomByte(rom, 0x400000L, (long)(r)) & 0x1F) | end;                                  // CC/F34D-F355
  if (one) fr |= 0x20;                                             // CC/F358-F361
  s[BR_FX_OBJ_FRAME + o] = (uint8_t)fr;
}
// CF/ECC2 (the IRQ chain, CF/E753, after the movers and before the compose, while an action runs): every object whose
// link $A437 is not negative takes a point -- bit 6: object (link & 7)'s 16-bit point; else combatant `link`'s live foot
// ($1D0C/$1D23, the high bytes zero). Ops 1C / 1D set and clear the link.
// The heading ops' WRAM: C1/6273 / C1/612D / C1/616F store it at $A5AA,X for the track's combatant, C1/628C / C1/6149 /
// C1/6193 at $A5B5,$A2B6 for an effect object (the orbit's arm reads it back when its angle operand is FF, C1/6E9A). The
// port keeps one heading per track (h->ascHead) and writes the ROM's byte from it.
void battleAscHeadMirror(CtBattleHost* h, int t) {
  if (t >= 8) { h->mem[BR_FX_OBJ_MOVE_HEADING + (t - 8)] = (uint8_t)h->ascHead[t]; return; }
  int c = (t >= 0 && t < 16) ? h->ascRole[t] : -1;
  if (c >= 0 && c < 11) h->mem[BR_HEADING + c] = (uint8_t)h->ascHead[t];
}
// `links` = $A437 as this frame's chain read it: before this iteration's script. Op 1C (C1/5694 `STA $A437,X`) is the
// main loop's, after the frame's IRQ chain, so the object takes the point at the NEXT frame's chain (MEASURED, the rule's
// cartridge, dual 5B: C1:56B3 stores $A437 = 00 at f1082, CF:ECED moves $A250 66 -> 93 at f1083); a link op 1D cleared
// was still followed by this frame's chain.
void battleFxObjFollow(CtBattleHost* h, const uint8_t* links) {
  uint8_t* s = h->mem;
  for (int o = 7; o >= 0; o--) {                                   // CF/ECC5-ED13 (X = 7..0)
    int link = links[o];
    if (link & 0x80) continue;                                     // CF/ECCE BMI
    int x, y;
    if (link & 0x40) {                                             // CF/ECEF-ED0E
      int k = link & 7;
      x = s[BR_FX_OBJ_X + 2 * k] | (s[BR_FX_OBJ_X + 1 + 2 * k] << 8); y = s[BR_FX_OBJ_Y + 2 * k] | (s[BR_FX_OBJ_Y + 1 + 2 * k] << 8);
    } else {                                                       // CF/ECD4-ECEA
      if (link >= 11) continue;
      x = battleNmiFootX(h, link);                                 // (the foot the chain read: before a script's store)
      y = battleNmiFootY(h, link);
    }
    s[BR_FX_OBJ_X + 2 * o] = (uint8_t)x; s[BR_FX_OBJ_X + 1 + 2 * o] = (uint8_t)(x >> 8);
    s[BR_FX_OBJ_Y + 2 * o] = (uint8_t)y; s[BR_FX_OBJ_Y + 1 + 2 * o] = (uint8_t)(y >> 8);
    h->ascScrX[8 + o] = x & 0xFF; h->ascScrY[8 + o] = y & 0xFF;   // the port's copy of the effect track's point
  }
}
// CC/F278 (C1/40B9, once per iteration of the action loop, before the script): every active object counts its dwell
// down; every active object whose dwell is 0 loads its next record.
void battleFxObjService(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int o = 0; o < 8; o++)                                      // CC/F278-F28B
    if (s[BR_FX_OBJ_ANIM_MODE + o] && s[BR_FX_OBJ_DWELL + o]) s[BR_FX_OBJ_DWELL + o]--;
  for (int o = 0; o < 8; o++)                                      // CC/F28D-F2A6
    if (s[BR_FX_OBJ_ANIM_MODE + o] && !s[BR_FX_OBJ_DWELL + o]) battleFxObjFrame(h, o);
}
// CC/F1E7 (C1/40BD): the four palette cycles ops 61-64 arm. A live cycle k counts $A3C1 down; at 0 it reloads $A3C5,
// steps $A3BD, and loads the record $A3C9 + $A3BD (back to $A3C9 past $A3CD) the way op 60 does -- CD:($9882 +
// idx*2) = [p, f], Y = (f & 3) * 8, six bytes D1:4100[p*6] or (f bit 7) fourteen D1:4400[p*14] into $2302 + Y.
void battleFxPalCycleService(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  if (!rom) return;
  for (int k = 0; k < 4; k++) {
    if (!s[BR_PALCYCLE_LIVE + k]) continue;                                  // CC/F1ED-F1F0
    if (--s[BR_PALCYCLE_COUNT + k]) continue;                                 // CC/F1F2-F1F5
    s[BR_PALCYCLE_COUNT + k] = s[BR_PALCYCLE_PERIOD + k];                                 // CC/F1F7-F1FA
    s[BR_PALCYCLE_STEP + k]++;                                               // CC/F1FD
    int idx = (s[BR_PALCYCLE_FIRST + k] + s[BR_PALCYCLE_STEP + k]) & 0xFF;              // CC/F200-F204
    if (idx > s[BR_PALCYCLE_LAST + k]) { s[BR_PALCYCLE_STEP + k] = 0; idx = s[BR_PALCYCLE_FIRST + k]; }   // CC/F207-F211
    long x = 0x0D0000L + ((((idx << 1) & 0xFF) + (s[BR_ANIM_PALETTE_TBL] | (s[BR_ANIM_PALETTE_TBL + 1] << 8))) & 0xFFFF);   // CC/F214-F21A
    if (x + 1 >= rl) continue;
    int p = CtRomByte(rom, 0x400000L, (long)(x)), f = CtRomByte(rom, 0x400000L, (long)(x + 1)), y = (f & 3) * 8;               // CC/F220-F231
    long src = (f & 0x80) ? (long)ROM_FXPAL7_TBL + p * 14L : (long)ROM_FXPAL3_TBL + p * 6L;
    int n = (f & 0x80) ? 14 : 6;
    for (int j = 0; j < n && src + j < rl; j++) s[BR_CGRAM_LIVE + 258 + y + j] = CtRomByte(rom, 0x400000L, (long)(src + j));
  }
}
