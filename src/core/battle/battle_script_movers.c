// battle_script_movers.c - the movers the script arms and the frame service runs: the orbits, the arcs, the homing move.
#include <stdlib.h>
#include "battle_ram.h"
#include "romview.h"
#include "tables/battle_trig.h"  // ctBattleFaceTab: the facing ops' aim law (C1/0222)
#include "battle_script_priv.h"

// C1/561F with the track 4 (`CMP #04 / BEQ` -> C1/563B-564E): every combatant of the $A018 list, up to a byte with
// bit 7, takes the point (`STA $1D0C,X / STA $1D23,X`). Ops 19 / 1A / 1B all end there. The writes are the main
// loop's, so the compose's copy keeps each foot as it found it (gOamPosScript). playthrough_leg_ledger.md, leg 114.
void battleAscTeleportList(CtBattleHost* h, int x, int y) {
  int cs[11], nc = battleAscCmbs(h, 4, cs);
  for (int i = 0; i < nc; i++) {
    battleAscFootMark(h, cs[i]);
    BT_LIVEX(h, cs[i]) = (uint8_t)x; BT_LIVEY(h, cs[i]) = (uint8_t)y;
    h->mem[BR_FOOT_X + cs[i]] = (uint8_t)x; h->mem[BR_FOOT_Y + cs[i]] = (uint8_t)y;
  }
}
// The combatants an op on track t acts on. Every combatant-side handler opens with the same split (C1/5806, C1/6D14,
// C1/74B4 ...): `LDA $A010 / CMP #08 / BCS` (an effect object: not a combatant), `CMP #04 / BEQ` (every entry of the
// $A018 list up to a byte with bit 7), else `TAX / LDA $A014,X` -- the one combatant of that role.
int battleAscCmbs(const CtBattleHost* h, int t, int* out) {
  int n = 0;
  if (t < 4 && t != 4) { int c = h->ascRole[t]; if (c >= 0 && c < 11) out[n++] = c; }
  if (t == 4) for (int i = 0; i < 11; i++) { int c = h->mem[BR_ACTION_ROLES + 4 + i]; if (c & 0x80) break; if (c < 11) out[n++] = c; }
  return n;
}
// Ops 10 / 11 / 12 on track 4 (C1/4FF7 `CMP #04` -> C1/5024-503F): C1/5135 arms the mover of every combatant of the
// $A018 list, each from its own foot and at its own speed, whatever its mover was doing; then C1/512C advances: no park, the
// next op runs while they go. The slides are the combatants', mode 0 of the service CF/EFAF (battleCmbMode4Frame), and
// outlive the track. battle_enemy_anim_script.md, "op 12 on track 4".
void battleAscSlideArmList(CtBattleHost* h, int gx, int gy) {
  uint8_t* s = h->mem;
  int cs[11], nc = battleAscCmbs(h, 4, cs);
  for (int i = 0; i < nc; i++) {
    int c = cs[i], x2 = 2 * c, sx = 0, sy = 0;
    int lx = BT_LIVEX(h, c) & 0xFF, ly = BT_LIVEY(h, c) & 0xFF;
    s[BR_MOVER_BASE_X + c] = (uint8_t)lx; s[BR_MOVER_BASE_Y + c] = (uint8_t)ly;                   // C1/5137-5144
    s[BR_MOVER_STEPS_LEFT + c] = (uint8_t)battleSlideArmSteps(lx, ly, gx, gy, s[BR_MOVER_SPEED + c], &sx, &sy);   // C1/5151-51A3
    battleAscSetFacing(h, c, ctBattleFaceTab[battleAtan2(lx, ly, gx, gy) & 0xFF]);                // C1/51A8-51AF
    s[BR_MOVER_GOAL_X + c] = (uint8_t)gx; s[BR_MOVER_GOAL_Y + c] = (uint8_t)gy;                   // C1/51B2-51BB
    s[BR_MOVER_RATE_COUNT + c] = 1; s[BR_MOVER_DONE + c] = 0; s[BR_MOVER_MODE + c] = 0;           // C1/51BE-51C7
    wr16(s, BR_MOVER_STEP_X + x2, (unsigned)sx & 0xFFFF); wr16(s, BR_MOVER_STEP_Y + x2, (unsigned)sy & 0xFFFF);     // C1/51D2-51DB
    wr16(s, BR_MOVER_SLIDE_X + x2, 0); wr16(s, BR_MOVER_SLIDE_Y + x2, 0);                         // C1/51DE-51E2
    s[BR_MOVER_LIVE + c] = 1;                                                                     // C1/51E8-51EA
  }
}
// $A4A4 / $A4AF, the combatant's draw offsets (signed): CF/EAE3 and CF/EAF8 add them to the cells' $1D0C / $1D23 -- the
// cells only, never the ground shadow (CF/EA8A reads the bare foot). The renderer reads the X one from WRAM and the Y one
// through ascHopY, which every writer here keeps equal to the byte.
void battleAscOffsetMirror(CtBattleHost* h, int c) { h->ascHopY[c] = (int)(int8_t)h->mem[BR_DRAW_OFFSET_Y + c]; }
// The orbit arm on a combatant (C1/6D25-6DB3, ops C0-C3 on tracks 0-4): the foot jumps to the centre ($1D0C/$1D23 := $A2B0 /
// $A2B2, kept as $AA74/$AA87), the angle starts at b -/+ the combatant's own speed $A324 (a bit 7 picks the sense), the
// radius is a & 7F, the count ($40 * c) / speed (C1/0089, C1/00D7: x/0 = FFFF), and the mover takes it in `mode` (3 = the
// orbit, 5 = the ellipse) -- the whole motion then lives in the draw offsets, the foot stays on the centre.
void battleAscOrbitCmbArm(CtBattleHost* h, int c, int A, int* B, int C, int mode) {
  uint8_t* s = h->mem;
  if (*B == 0xFF) *B = s[BR_HEADING + c];                                       // C1/6D34-6D3D
  battleAscFootMark(h, c);                                                  // (THE ORBIT ARM'S FOOT: the main loop's store)
  s[BR_ORBIT_CENTRE_X + c] = s[BR_FOOT_X + c] = s[BR_RESOLVED_POINT_X]; s[BR_ORBIT_CENTRE_Y + c] = s[BR_FOOT_Y + c] = s[BR_RESOLVED_POINT_Y];   // C1/6D40-6D55
  BT_LIVEX(h, c) = s[BR_RESOLVED_POINT_X]; BT_LIVEY(h, c) = s[BR_RESOLVED_POINT_Y];
  int sp = s[BR_MOVER_SPEED + c];
  if (!(A & 0x80)) { s[BR_ORBIT_ANGLE + c] = (uint8_t)(*B - sp); s[BR_ORBIT_ANGLE_STEP + c] = (uint8_t)sp; }      // C1/6D5C-6D6B
  else             { s[BR_ORBIT_ANGLE + c] = (uint8_t)(*B + sp); s[BR_ORBIT_ANGLE_STEP + c] = (uint8_t)(-sp); }   // C1/6D6E-6D7F
  s[BR_ORBIT_RADIUS + c] = (uint8_t)(A & 0x7F); s[BR_MOVER_RATE_COUNT + c] = 1; s[BR_MOVER_MODE + c] = (uint8_t)mode; s[BR_MOVER_DONE + c] = 0;   // C1/6D82-6D92
  unsigned q = sp ? (((unsigned)(0x40 * C)) & 0xFFFF) / (unsigned)sp : 0xFFFF;               // C1/6D95-6DAA
  wr16(s, BR_ORBIT_COUNT + 2 * c, q);
  s[BR_MOVER_LIVE + c] = 1;                                                         // C1/6DAD-6DAF
}
// ---- CF/F9FB: r * sin(a), the $C0:F900 table ----
// The table is read every 4th byte (256 entries, the magnitude 0..255 with 255 at a = $40), negated for a >= $80; the
// answer is the high byte of the hardware product, (r * v) >> 8 in 8-bit two's complement (r = 12 gives +11 at
// a = $40, -12 at a = $C0). battle_effect_orbit.md sec. 3.
static int battleFxSinScaled(const uint8_t* rom, long romLen, int ang, int r) {
  int idx = (ang * 4) & 0x3FF;
  int v = (0xF900 + idx < romLen) ? CtRomByte(rom, 0x400000L, (long)(0xF900 + idx)) : 0;
  if (idx >= 0x200) v = -v;
  return (int)(((uint32_t)((r & 0xFF) * (v & 0xFFFF)) & 0xFFFF) >> 8);
}
// CF/F957, the movers' arrival test: |$CC - $CE| < $D1 and |$CD - $CF| < $D1, 8-bit differences made absolute (a
// difference of exactly 0x80 stays 0x80 and never counts as near); $D0 = 1 when both hold.
static int battleFxNear(int cx, int cy, int tx, int ty, int thr) {
  int dx = (cx - tx) & 0xFF; if (dx & 0x80) dx = (-dx) & 0xFF;               // CF/F959-F962
  int dy = (cy - ty) & 0xFF; if (dy & 0x80) dy = (-dy) & 0xFF;               // CF/F967-F970
  return dx < thr && dy < thr;                                              // CF/F963 / F971 `CMP $D1 / BCS`
}
unsigned rd16(const uint8_t* s, int a) { return (unsigned)(s[a] | (s[a + 1] << 8)); }
void wr16(uint8_t* s, int a, unsigned v) { s[a] = (uint8_t)v; s[a + 1] = (uint8_t)(v >> 8); }
// C1/6671 -- op D2's deltas: $82/$83 = the signs (goal < position), $DE/$E0 = |dx|/|dy| (8-bit), $A880/$A882 = 4 * the
// signed deltas (16-bit), $AAF9 = position.x -/+ |dx|/2, $AAFA = position.y -/+ |dy|/2 then minus 0x40 floored at 0 (the
// hop's midpoint), $AAFC = 0x24 (16-bit).
void battleLaw6671(uint8_t* s, int lx, int ly, int gx, int gy, unsigned* sx, unsigned* sy) {
  int dx = (gx - lx) & 0xFF, negx = gx < lx, dy = (gy - ly) & 0xFF, negy = gy < ly;   // C1/6677-6697
  int ax = negx ? (-dx) & 0xFF : dx, ay = negy ? (-dy) & 0xFF : dy;            // C1/6699-66AD (`EOR $D8 / SEC / SBC $D8`)
  unsigned ux = (unsigned)(ax << 2) & 0xFFFF, uy = (unsigned)(ay << 2) & 0xFFFF;   // C1/66B1-66BC
  if (negx) ux = (0u - ux) & 0xFFFF;                                          // C1/66C8-66CF
  if (negy) uy = (0u - uy) & 0xFFFF;                                          // C1/66F3-66FA
  s[BR_HOP_MIDPOINT_X] = (uint8_t)(negx ? lx - (ax >> 1) : lx + (ax >> 1));               // C1/66D5-66DF / 66E4-66EA
  int my = negy ? ly - (ay >> 1) : ly + (ay >> 1);                            // C1/6700-670A / 670F-6715
  my &= 0xFF; my = (my >= 0x40) ? my - 0x40 : 0;                              // C1/6718-6722
  s[BR_HOP_MIDPOINT_Y] = (uint8_t)my;
  s[BR_ASC_D4_TIMER] = 0x24; s[BR_ASC_D4_TIMER + 1] = 0;                                            // C1/6725-672A
  wr16(s, BR_MOVE_LAW_X, ux); wr16(s, BR_MOVE_LAW_Y, uy); *sx = ux; *sy = uy;
}
// C1/65BA -- the linear law's unit steps: the dominant axis 0x100 per step, the other (minor << 8) / dominant (C1/010D,
// C1/00D7: x/0 = FFFF), signed; $AAFE = the dominant distance (8-bit); returns it.
int battleLaw65BA(uint8_t* s, int lx, int ly, int gx, int gy, unsigned* ux, unsigned* uy) {
  int dx = (gx - lx) & 0xFF, negx = gx < lx, dy = (gy - ly) & 0xFF, negy = gy < ly;
  int ax = negx ? (-dx) & 0xFF : dx, ay = negy ? (-dy) & 0xFF : dy;            // C1/65E4-65F8
  unsigned x, y; int dom;
  if (ax >= ay) { dom = ax; x = 0x100; y = ax ? ((unsigned)(ay << 8) / (unsigned)ax) & 0xFFFF : 0xFFFF; }   // C1/65FA-6622
  else          { dom = ay; y = 0x100; x = ((unsigned)(ax << 8) / (unsigned)ay) & 0xFFFF; }                // C1/6624-6647
  s[BR_ASC_D5_TIMER] = (uint8_t)dom;                                                   // C1/6602 / C1/662A `STA $AAFE`
  if (negx) x = (0u - x) & 0xFFFF;                                            // C1/664A-665A
  if (negy) y = (0u - y) & 0xFFFF;                                            // C1/665D-666D
  wr16(s, BR_MOVE_LAW_X, x); wr16(s, BR_MOVE_LAW_Y, y); *ux = x; *uy = y;
  return dom;
}
// C1/7313 -- the D3 timers: $AAFE = $AAFE / speed (C1/00D7, x/0 = FFFF), then the two 16-bit timers are balanced: $AAFC >=
// $AAFE -> $AAFE = $AAFC - $AAFE and $AAFC = 0; else $AAFC = $AAFE - $AAFC and $AAFE = 0.
void battleLaw7313(uint8_t* s, int speed) {
  unsigned fe = speed ? (unsigned)s[BR_ASC_D5_TIMER] / (unsigned)(speed & 0xFF) : 0xFFFF;   // C1/7313-7321 (`LDA $AAFE / STZ $B2`)
  unsigned fc = rd16(s, BR_ASC_D4_TIMER);
  if (fc >= fe) { wr16(s, BR_ASC_D5_TIMER, fc - fe); wr16(s, BR_ASC_D4_TIMER, 0); }               // C1/7326-732D / 733F-7345
  else          { wr16(s, BR_ASC_D4_TIMER, fe - fc); wr16(s, BR_ASC_D5_TIMER, 0); }               // C1/732F-733D
}
// Mode 0 (CF/F4B2): the straight slide of op D3 (and the 11/12 family for scratch objects): the 8.8 accumulators
// $A8EA/$A910 (Y = slot*2) take the steps $A89E/$A8C4, the position is base $A368/$A37B + the high bytes, $ABF6 counts
// the steps down and its zero sets $A1E0.
static void battleFxMode0(uint8_t* s, int y) {
  int x2 = y * 2;
  if (s[BR_FX_MOVER_DONE + y]) return;                                                 // CF/F4B4-F4B7
  if (s[BR_FX_MOVER_STEPS_LEFT + y]) {                                                       // CF/F4B9-F4BC
    wr16(s, BR_FX_MOVER_SLIDE_X + x2, (rd16(s, BR_FX_MOVER_STEP_X + x2) + rd16(s, BR_FX_MOVER_SLIDE_X + x2)) & 0xFFFF);   // CF/F4C2-F4C8
    wr16(s, BR_FX_MOVER_SLIDE_Y + x2, (rd16(s, BR_FX_MOVER_STEP_Y + x2) + rd16(s, BR_FX_MOVER_SLIDE_Y + x2)) & 0xFFFF);   // CF/F4CC-F4D2
    s[BR_FX_OBJ_X + x2] = (uint8_t)(s[BR_FX_MOVER_SLIDE_X + 1 + x2] + s[BR_FX_MOVER_BASE_X + y]); s[BR_FX_OBJ_X + 1 + x2] = 0;   // CF/F4DC-F4E7
    s[BR_FX_OBJ_Y + x2] = (uint8_t)(s[BR_FX_MOVER_SLIDE_Y + 1 + x2] + s[BR_FX_MOVER_BASE_Y + y]); s[BR_FX_OBJ_Y + 1 + x2] = 0;   // CF/F4EA-F4F5
    if (--s[BR_FX_MOVER_STEPS_LEFT + y] != 0) return;                                        // CF/F4F8-F4FB
  }
  s[BR_FX_MOVER_DONE + y] = 1;                                                         // CF/F4FD-F4FF
}
// Mode 4 (CF/F6E2): op D2's hop-slide. Falling ($A9F4), the object is tested against its goal $A38E/$A3A1 (0x18 px,
// then 1 px once $AB0B is raised) -> done $A1E0; else the slide accumulators step and four sub-steps of the hop run
// (velocity $A94C, decrement $A9CE, reset $AA53, height $A998). battle_effect_orbit.md sec. 6.2.
static void battleFxMode4(uint8_t* s, int y) {
  int x2 = y * 2, x4 = y * 4;
  if (s[BR_FX_HOP_PHASE + x2]) {                                                      // CF/F6E4-F6E7
    int thr = s[BR_FX_MOVER_ARRIVAL_LATCH + y] ? 1 : 0x18;                                      // CF/F6FF-F706 / F716-F718
    if (battleFxNear(s[BR_FX_OBJ_X + x2], s[BR_FX_OBJ_Y + x2], s[BR_FX_MOVER_GOAL_X + y], s[BR_FX_MOVER_GOAL_Y + y], thr)) {   // CF/F708 / F71A
      s[BR_FX_MOVER_DONE + y]++;                                                       // CF/F70F / F721
      if (thr == 0x18) s[BR_FX_MOVER_ARRIVAL_LATCH + y]++;                                      // CF/F712
      return;
    }
  }
  wr16(s, BR_FX_MOVER_SLIDE_X + x2, (rd16(s, BR_FX_MOVER_STEP_X + x2) + rd16(s, BR_FX_MOVER_SLIDE_X + x2)) & 0xFFFF);   // CF/F729-F72F
  wr16(s, BR_FX_MOVER_SLIDE_Y + x2, (rd16(s, BR_FX_MOVER_STEP_Y + x2) + rd16(s, BR_FX_MOVER_SLIDE_Y + x2)) & 0xFFFF);   // CF/F733-F739
  for (int k = 0; k < 4; k++) {                                              // CF/F73F `LDX #0004 / STX $CC`
    unsigned vel = rd16(s, BR_FX_HOP_VELOCITY + x4), dec = rd16(s, BR_FX_HOP_DECEL + x2);
    if (!s[BR_FX_HOP_PHASE + x2]) {                                                   // CF/F74A-F74D
      if (vel >= dec) wr16(s, BR_FX_HOP_VELOCITY + x4, vel - dec);                       // CF/F74F-F759
      else { wr16(s, BR_FX_HOP_VELOCITY + x4, 0); wr16(s, BR_FX_HOP_VELOCITY + 2 + x4, 0); wr16(s, BR_FX_HOP_PHASE + x2, 1); s[BR_FX_MOVER_DONE + y]++; }   // CF/F75B-F76C
    } else {
      if (vel + dec <= 0xFFFF) wr16(s, BR_FX_HOP_VELOCITY + x4, vel + dec);              // CF/F76F-F779
      else { wr16(s, BR_FX_HOP_VELOCITY + x4, rd16(s, BR_FX_HOP_VELOCITY_RESET + x2)); wr16(s, BR_FX_HOP_VELOCITY + 2 + x4, 0); wr16(s, BR_FX_HOP_PHASE + x2, 0); }   // CF/F77B-F785
    }
    uint32_t v = rd16(s, BR_FX_HOP_VELOCITY + x4) | (rd16(s, BR_FX_HOP_VELOCITY + 2 + x4) << 16);
    uint32_t hgt = rd16(s, BR_FX_HOP_HEIGHT + x4) | (rd16(s, BR_FX_HOP_HEIGHT + 2 + x4) << 16);
    hgt = s[BR_FX_HOP_PHASE + x2] ? (hgt - v) : (hgt + v);                            // CF/F788-F7B2
    wr16(s, BR_FX_HOP_HEIGHT + x4, hgt & 0xFFFF); wr16(s, BR_FX_HOP_HEIGHT + 2 + x4, (hgt >> 16) & 0xFFFF);
  }
  int h04 = s[BR_FX_HOP_HEIGHT + 2 + x4];                                                  // CF/F7B9 `LDA $A99A,Y / STA $04` (the low byte is read back)
  s[BR_FX_OBJ_X + x2] = (uint8_t)(s[BR_FX_MOVER_SLIDE_X + 1 + x2] + s[BR_FX_MOVER_BASE_X + y]); s[BR_FX_OBJ_X + 1 + x2] = 0;   // CF/F7C5-F7D0
  int yy = s[BR_FX_MOVER_SLIDE_Y + 1 + x2] + s[BR_FX_MOVER_BASE_Y + y] - h04;                             // CF/F7D9-F7E0 / F7E8-F7EF
  if (!s[BR_FX_HOP_HEIGHT_ONCE + x2]) yy -= h04;                                            // CF/F7D3-F7D6: cleared -> twice
  s[BR_FX_OBJ_Y + x2] = (uint8_t)yy; s[BR_FX_OBJ_Y + 1 + x2] = 0;                          // CF/F7E2 / F7F4-F7F8
}
// ---- Mover mode 7: op 15's homing turn (combatant CF/F405, effect object CF/F884) ----
// Each tick: the arrival test CF/F957 ($D1 = 0x10) raises the done flag ($A19D | $A1E0); else CF/FA43 takes the
// bearing $AC52 and the heading ($AC11 | $AC1C) turns toward it up to `speed` units, by the direction byte ($AC37 |
// $AC42), to the lock ($AC24 | $AC2F); the facing follows (C0/F700) and the object steps `speed` px (CF/F9FB).
// battle_asc_ops_orbit_shake_offsets.md.
static int battleMode7Turn(uint8_t* s, int headAt, int lockAt, int dirAt, int speed, int bearing) {
  int a = s[headAt];
  if (s[lockAt]) a = bearing;                                                 // CF/F441-F449 / CF/F8D2-F8DA
  else if (a != bearing) {                                                    // CF/F44B-F451
    int d = s[dirAt] ? -1 : 1;
    for (int y = speed & 0xFF, first = 1; first || y; first = 0) {            // `DEY / BNE` (speed 0 runs 256)
      a = (a + d) & 0xFF;
      if (a == bearing) { s[lockAt]++; break; }                               // CF/F478 / CF/F909 INC the lock
      y = (y - 1) & 0xFF; if (!y) break;
    }
  }
  s[headAt] = (uint8_t)a;                                                     // CF/F47B / CF/F90C
  return a;
}
static void battleCmbMode7(CtBattleHost* h, int c) {
  uint8_t* s = h->mem;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int x = BT_LIVEX(h, c) & 0xFF, y = BT_LIVEY(h, c) & 0xFF;                    // $1D0C/$1D23 (the port's live foot)
  if (battleFxNear(x, y, s[BR_MOVER_GOAL_X + c], s[BR_MOVER_GOAL_Y + c], 0x10)) { s[BR_MOVER_DONE + c]++; return; }   // CF/F407-F435
  int b = battleAtan2(x, y, s[BR_MOVER_GOAL_X + c], s[BR_MOVER_GOAL_Y + c]);                   // CF/F436 JSR CF/FA43
  int sp = s[BR_MOVER_SPEED + c];
  int a = battleMode7Turn(s, 0xAC11 + c, 0xAC24 + c, 0xAC37 + c, sp, b);     // CF/F439-F47B
  battleAscSetFacing(h, c, ctBattleFaceTab[a]);                               // CF/F47E-F485 `STA $96DB,X`
  if (!rom) return;
  int dy = battleFxSinScaled(rom, rl, a, sp), dx = battleFxSinScaled(rom, rl, (a + 0x40) & 0xFF, sp);   // CF/F488-F49B
  y = (y + dy) & 0xFF; x = (x + dx) & 0xFF;                                   // CF/F49D-F4AE (8-bit adds)
  s[BR_FOOT_Y + c] = (uint8_t)y; s[BR_FOOT_X + c] = (uint8_t)x;
  BT_LIVEX(h, c) = x; BT_LIVEY(h, c) = y;
}
static void battleFxMode7(CtBattleHost* h, int o) {
  uint8_t* s = h->mem; int x2 = o * 2;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  int x = (s[BR_FX_OBJ_X + 1 + x2] & 0x80) ? 0 : s[BR_FX_OBJ_X + x2];                      // CF/F888-F893
  int y = (s[BR_FX_OBJ_Y + 1 + x2] & 0x80) ? 0 : s[BR_FX_OBJ_Y + x2];                      // CF/F898-F8A3
  if (battleFxNear(x, y, s[BR_FX_MOVER_GOAL_X + o], s[BR_FX_MOVER_GOAL_Y + o], 0x10)) { s[BR_FX_MOVER_DONE + o]++; return; }   // CF/F8A8-F8C6
  int b = battleAtan2(x, y, s[BR_FX_MOVER_GOAL_X + o], s[BR_FX_MOVER_GOAL_Y + o]);                   // CF/F8C7 JSR CF/FA43
  int sp = s[BR_FX_MOVER_SPEED + o];
  int a = battleMode7Turn(s, 0xAC1C + o, 0xAC2F + o, 0xAC42 + o, sp, b);     // CF/F8CA-F90C
  s[BR_FX_OBJ_FACING + o] = ctBattleFaceTab[a];                                         // CF/F90F-F916
  if (!rom) return;
  int dy = (int8_t)(uint8_t)battleFxSinScaled(rom, rl, a, sp);               // CF/F919-F929 ($CA/$CB sign-extended)
  int dx = (int8_t)(uint8_t)battleFxSinScaled(rom, rl, (a + 0x40) & 0xFF, sp);   // CF/F92B-F93C ($CC/$CD)
  unsigned ny = (rd16(s, BR_FX_OBJ_Y + x2) + (unsigned)dy) & 0xFFFF;              // CF/F940-F950 (16-bit)
  unsigned nx = (rd16(s, BR_FX_OBJ_X + x2) + (unsigned)dx) & 0xFFFF;
  wr16(s, BR_FX_OBJ_Y + x2, ny); wr16(s, BR_FX_OBJ_X + x2, nx);
}
// C1/53B0: op 15's turn direction ($AC37 / $AC42): 0 turns the heading +1 per unit, 1 turns it -1. $86 = the bearing's
// quadrant ($DB >> 6, C1/0118), $87 = the start heading's ($82 >> 6); the same quadrant -> 1 when heading >= bearing; the
// opposite quadrant -> C1/53FA `(heading + 80) & FF < bearing` gives 1; an adjacent one decides by the pair, as read.
int battleOp15TurnDir(int head, int bear) {
  int qb = (bear >> 6) & 3, qh = (head >> 6) & 3;
  if (qh == qb) return (head >= bear) ? 1 : 0;                                // C1/53BE-53C8
  int opp = (((head + 0x80) & 0xFF) < bear) ? 1 : 0;                          // C1/53FA-5401
  static const int t[4][4] = {                                                // [qh][qb]: 0 / 1 / 2 = the C1/53FA test
    { -1, 0, 2, 1 },                                                          // C1/53CA-53D6
    {  1, -1, 0, 2 },                                                         // C1/53D8-53E3
    {  2, 1, -1, 0 },                                                         // C1/53E5-53EF
    {  0, 2, 1, -1 } };                                                       // C1/53F1-53F8
  int r = t[qh][qb];
  return (r == 2) ? opp : r;
}
// The combatant mover's mode 4 (CF/F23D, from CF/EFAF's loop over the $A337-live combatants, rate $A2EB / $A2FE): the
// object's machine on the combatant arrays (phase $A9DE, goal $A383/$A396, done $A19D, draw offset $A4AF). Only a
// mode-4 arm goes through here, not the port's own movers of ops 11/12/98... battle_effect_orbit.md sec. 6.2.
static void battleCmbMode4Frame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int c = 10; c >= 0; c--) {                                            // CF/EFBD `LDX #000A` down to 0
    if (!s[BR_MOVER_LIVE + c]) continue;                                            // CF/EFC4-EFC7
    if (--s[BR_MOVER_RATE_COUNT + c] != 0) continue;                                      // CF/EFC9-EFCC
    s[BR_MOVER_RATE_COUNT + c] = s[BR_MOVER_RATE_RELOAD + c];                                           // CF/EFCE-EFD1
    { long rl = 0; const uint8_t* rom = CtBattleRom(&rl); int mode = s[BR_MOVER_MODE + c];
      if ((mode == 3 || mode == 5) && rom) {                                 // CF/F1F8 / CF/F354: the orbit / ellipse
        if (s[BR_MOVER_DONE + c]) continue;                                         //   done -> RTS
        int r = s[BR_ORBIT_RADIUS + c];
        s[BR_ORBIT_ANGLE + c] = (uint8_t)(s[BR_ORBIT_ANGLE + c] + s[BR_ORBIT_ANGLE_STEP + c]);           //   the angle steps
        s[BR_DRAW_OFFSET_Y + c] = (uint8_t)battleFxSinScaled(rom, rl, s[BR_ORBIT_ANGLE + c], mode == 5 ? (r >> 1) : r);   // r*sin -> Y
        s[BR_DRAW_OFFSET_X + c] = (uint8_t)battleFxSinScaled(rom, rl, (s[BR_ORBIT_ANGLE + c] + 0x40) & 0xFF, r);          // r*cos -> X
        unsigned cnt = (rd16(s, BR_ORBIT_COUNT + 2 * c) - 1) & 0xFFFF; wr16(s, BR_ORBIT_COUNT + 2 * c, cnt);
        if (!cnt) s[BR_MOVER_DONE + c]++;
        battleAscOffsetMirror(h, c);
        continue;
      }
      if (mode == 6 && rom) {                                                // CF/F39F -> CF/F3BA: the shake
        if (--s[BR_SHAKE_TICKS_LEFT + c] == 0) { s[BR_DRAW_OFFSET_X + c] = s[BR_DRAW_OFFSET_Y + c] = 0; s[BR_MOVER_LIVE + c] = 0; }
        else if (--s[BR_SHAKE_FLIP_COUNT + c] == 0) {
          s[BR_SHAKE_FLIP_COUNT + c] = s[BR_SHAKE_FLIP_PERIOD + c];
          s[BR_SHAKE_AT_REST + c] ^= 1;
          if (s[BR_SHAKE_AT_REST + c]) { s[BR_DRAW_OFFSET_X + c] = s[BR_DRAW_OFFSET_Y + c] = 0; }          //   at rest
          else { int r = s[BR_SHAKE_RADIUS + c];                                      //   displaced along its heading
                 s[BR_DRAW_OFFSET_Y + c] = (uint8_t)battleFxSinScaled(rom, rl, s[BR_HEADING + c], r);
                 s[BR_DRAW_OFFSET_X + c] = (uint8_t)battleFxSinScaled(rom, rl, (s[BR_HEADING + c] + 0x40) & 0xFF, r); }
        }
        if (c == 3 && s[BR_SLOT6_FOLLOWS_SLOT0]) { s[BR_DRAW_OFFSET_X + 9] = s[BR_DRAW_OFFSET_X + 3]; s[BR_DRAW_OFFSET_Y + 9] = s[BR_DRAW_OFFSET_Y + 3]; battleAscOffsetMirror(h, 9); }   // CF/F3A2
        battleAscOffsetMirror(h, c);
        continue;
      }
      if (mode == 0) {                                                       // CF/F03E: a slide of a track-4 op 10 / 11 / 12
        if (s[BR_MOVER_DONE + c]) continue;                                  // CF/F040-F043
        if (s[BR_MOVER_STEPS_LEFT + c]) {                                                 // CF/F045-F048 (a zero count: done at once)
          int x2 = c * 2;
          wr16(s, BR_MOVER_SLIDE_X + x2, (rd16(s, BR_MOVER_STEP_X + x2) + rd16(s, BR_MOVER_SLIDE_X + x2)) & 0xFFFF);   // CF/F04E-F054
          wr16(s, BR_MOVER_SLIDE_Y + x2, (rd16(s, BR_MOVER_STEP_Y + x2) + rd16(s, BR_MOVER_SLIDE_Y + x2)) & 0xFFFF);   // CF/F058-F05E
          BT_LIVEX(h, c) = s[BR_FOOT_X + c] = (uint8_t)(s[BR_MOVER_SLIDE_X + 1 + x2] + s[BR_MOVER_BASE_X + c]);   // CF/F069-F06F
          BT_LIVEY(h, c) = s[BR_FOOT_Y + c] = (uint8_t)(s[BR_MOVER_SLIDE_Y + 1 + x2] + s[BR_MOVER_BASE_Y + c]);   // CF/F073-F079
          if (--s[BR_MOVER_STEPS_LEFT + c]) continue;                                     // CF/F07C-F07F
        }
        s[BR_MOVER_DONE + c] = 1;                                            // CF/F081-F083 ($A337 stays set)
        continue;
      }
      if (mode == 7) { battleCmbMode7(h, c); continue; }                   // CF/F405: op 15's homing turn
      if (mode != 4) continue;                                               // CF/EFE1-EFE6 (modes 1 and 2, and a track's own mode 0, live in the port's fields)
    }
    int x2 = c * 2, x4 = c * 4;
    if (s[BR_HOP_PHASE + x2]) {                                                    // CF/F23D-F242
      int thr = s[BR_MOVER_ARRIVAL_LATCH + c] ? 1 : 0x10;                                    // CF/F25A-F261 / F278-F27A
      if (battleFxNear(s[BR_FOOT_X + c], s[BR_FOOT_Y + c], s[BR_MOVER_GOAL_X + c], s[BR_MOVER_GOAL_Y + c], thr)) {   // CF/F263 / F27C
        if (thr == 0x10) { if (s[BR_DRAW_OFFSET_Y + c] >= 0xE8) { s[BR_MOVER_DONE + c]++; s[BR_MOVER_ARRIVAL_LATCH + c]++; goto mirror; } }   // CF/F26A-F277
        else { s[BR_MOVER_DONE + c]++; goto mirror; }                               // CF/F283-F286
      }
    }
    wr16(s, BR_MOVER_SLIDE_X + x2, (rd16(s, BR_MOVER_STEP_X + x2) + rd16(s, BR_MOVER_SLIDE_X + x2)) & 0xFFFF);   // CF/F28B-F291
    wr16(s, BR_MOVER_SLIDE_Y + x2, (rd16(s, BR_MOVER_STEP_Y + x2) + rd16(s, BR_MOVER_SLIDE_Y + x2)) & 0xFFFF);   // CF/F295-F29B
    for (int k = 0; k < 4; k++) {                                            // CF/F2A1 `LDX #0004 / STX $CC`
      unsigned vel = rd16(s, BR_HOP_VELOCITY + x4), dec = rd16(s, BR_HOP_DECEL + x2);
      if (!s[BR_HOP_PHASE + x2]) {                                                 // CF/F2AC-F2AF
        if (vel >= dec) wr16(s, BR_HOP_VELOCITY + x4, vel - dec);                     // CF/F2B1-F2BB
        else { wr16(s, BR_HOP_VELOCITY + x4, 0); wr16(s, BR_HOP_VELOCITY + 2 + x4, 0); wr16(s, BR_HOP_PHASE + x2, 1); s[BR_MOVER_DONE + c]++; }   // CF/F2BD-F2CE
      } else {
        if (vel + dec <= 0xFFFF) wr16(s, BR_HOP_VELOCITY + x4, vel + dec);            // CF/F2D1-F2DB
        else { wr16(s, BR_HOP_VELOCITY + x4, rd16(s, BR_HOP_VELOCITY_RESET + x2)); wr16(s, BR_HOP_VELOCITY + 2 + x4, 0); wr16(s, BR_HOP_PHASE + x2, 0); }   // CF/F2DD-F2E7
      }
      uint32_t v = rd16(s, BR_HOP_VELOCITY + x4) | (rd16(s, BR_HOP_VELOCITY + 2 + x4) << 16);
      uint32_t hgt = rd16(s, BR_HOP_HEIGHT + x4) | (rd16(s, BR_HOP_HEIGHT + 2 + x4) << 16);
      hgt = s[BR_HOP_PHASE + x2] ? (hgt - v) : (hgt + v);                          // CF/F2EA-F314
      wr16(s, BR_HOP_HEIGHT + x4, hgt & 0xFFFF); wr16(s, BR_HOP_HEIGHT + 2 + x4, (hgt >> 16) & 0xFFFF);
    }
    { int h04 = s[BR_HOP_HEIGHT + 2 + x4];                                              // CF/F31B `LDA $A96E,Y / STA $04`
      s[BR_FOOT_X + c] = (uint8_t)(s[BR_MOVER_SLIDE_X + 1 + x2] + s[BR_MOVER_BASE_X + c]);             // CF/F327-F32E
      s[BR_FOOT_Y + c] = (uint8_t)(s[BR_MOVER_SLIDE_Y + 1 + x2] + s[BR_MOVER_BASE_Y + c]);             // CF/F331-F338
      s[BR_DRAW_OFFSET_Y + c] = (uint8_t)(s[BR_HOP_HEIGHT_ONCE + x2] ? (0 - h04) : (0 - h04 - h04)); }   // CF/F33B-F350
  mirror:
    BT_LIVEX(h, c) = s[BR_FOOT_X + c]; BT_LIVEY(h, c) = s[BR_FOOT_Y + c];            // the port's live foot
    h->ascHopY[c] = (int)(int8_t)s[BR_DRAW_OFFSET_Y + c];                              // the draw offset (CF/EAF8 adds it to $1D23)
  }
}
// ---- CF/EFED-F01B: the effect-object mover, once a frame over the eight scratch objects ----
// Per moving object ($A342,X) on its rate countdown ($A2F6,X, reload $A309,X): `JSR ($F02E,X)` by the mode $A878,X.
// Mode 3 (CF/F68D) is the orbit: the angle $AAA5,Y += $AADE,Y, the point $A240,X / $A250,X = the centre $AA7F,Y /
// $AA92,Y + r * cos / sin (r = $AAF1,Y, CF/F9FB), the count $AAC3,X down to the done flag $A1E0,Y. A slot in a mode
// the port does not drive from this table is named. The port mirrors the object's position into the track that owns
// it (slot Y = track - 8, C1/4C0F-4C92). battle_effect_orbit.md sec. 3.
void battleEffectMoverFrame(CtBattleHost* h) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  uint8_t* s = h->mem;
  if (!rom) return;
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_ORBTRACE"); tr = (e && *e) ? 1 : 0; }
  int any = 0;
  battleCmbMode4Frame(h);                                                    // CF/EFAF: the combatants' loop runs first and falls into CF/EFED
  for (int y = 7; y >= 0; y--) {
    if (!s[BR_FX_MOVER_LIVE + y]) continue;
    int mode = s[BR_FX_OBJ_MOVER_MODE + y];
    if (mode == 2) continue;                                                // CF/F61F: battleAscMoverFrame's (the track's fields)
    if (mode != 0 && mode != 3 && mode != 4 && mode != 5 && mode != 7) {
      static int said = 0;
      if (!said) { said = 1; fprintf(stderr, "effmover: slot %d in mode %d (CF/F02E[%d]) -- only modes 0, 3, 4, 5 and 7 are driven here\n", y, mode, mode); }
      continue;
    }
    any = 1;
    if (--s[BR_FX_MOVER_RATE_COUNT + y] != 0) continue;                                    // CF/EFF9 DEC $A2F6,X / BNE
    s[BR_FX_MOVER_RATE_COUNT + y] = s[BR_FX_MOVER_RATE_RELOAD + y];                                          // CF/EFFE-F001 the rate reload
    if (mode == 0) { battleFxMode0(s, y); h->ascScrX[y + 8] = s[BR_FX_OBJ_X + y * 2]; h->ascScrY[y + 8] = s[BR_FX_OBJ_Y + y * 2]; continue; }
    if (mode == 7) { battleFxMode7(h, y);                                   // CF/F884 (no done test of its own: an
                     h->ascScrX[y + 8] = s[BR_FX_OBJ_X + y * 2]; h->ascScrY[y + 8] = s[BR_FX_OBJ_Y + y * 2]; continue; }   // arrived object re-increments $A1E0)
    if (mode == 4) { battleFxMode4(s, y); h->ascScrX[y + 8] = s[BR_FX_OBJ_X + y * 2]; h->ascScrY[y + 8] = s[BR_FX_OBJ_Y + y * 2]; continue; }
    if (s[BR_FX_MOVER_DONE + y]) continue;                                            // CF/F68F: done
    if (mode == 5) {                                                        // CF/F7FC: the depth against combatant $AB4F,
      int X = (y * 11 + s[BR_FX_OBJ_ORDER_COMBATANT + y]) & 0xFF;                              //   decided on the angle before this tick's step
      s[BR_FX_OBJ_ORDER + X] = (uint8_t)((s[BR_FX_OBJ_ORDER + X] & 0x3F) | (s[BR_FX_OBJ_ORBIT_ANGLE + y] < 0x80 ? 0x80 : 0x40));
      // The compose that follows in the same IRQ chain reads this byte as the mover just left it, like the point it moves
      // (the tick's head latched the matrix before the movers). battle_picture_lags.md, "Source notes" (leg 150).
      if (!h->composeHeld && X < (int)sizeof h->fxObjMatCmp) h->fxObjMatCmp[X] = s[BR_FX_OBJ_ORDER + X];   // (THE ORBIT'S DEPTH)
    }
    int r = s[BR_FX_ORBIT_RADIUS + y];                                                  // CF/F694 -> $00
    s[BR_FX_OBJ_ORBIT_ANGLE + y] = (uint8_t)(s[BR_FX_OBJ_ORBIT_ANGLE + y] + s[BR_FX_ORBIT_ANGLE_STEP + y]);               // CF/F699-F6A0 the angle += the step
    int cc = battleFxSinScaled(rom, romLen, s[BR_FX_OBJ_ORBIT_ANGLE + y], mode == 5 ? (r >> 1) : r);   // CF/F6A3 -> $CC (mode 5: r/2)
    int cd = battleFxSinScaled(rom, romLen, (s[BR_FX_OBJ_ORBIT_ANGLE + y] + 0x40) & 0xFF, r);   // CF/F6A9-F6B1 -> $CD
    int x2 = y * 2;
    s[BR_FX_OBJ_X + x2] = (uint8_t)(s[BR_FX_ORBIT_CENTRE_X + y] + cd);                         // CF/F6B6-F6BB
    s[BR_FX_OBJ_Y + x2] = (uint8_t)(s[BR_FX_ORBIT_CENTRE_Y + y] + cc);                         // CF/F6BF-F6C4
    int cnt = (s[BR_FX_ORBIT_COUNT + x2] | (s[BR_FX_ORBIT_COUNT + 1 + x2] << 8)) - 1;                 // CF/F6C7-F6D5 (16-bit, borrow through)
    s[BR_FX_ORBIT_COUNT + x2] = (uint8_t)cnt; s[BR_FX_ORBIT_COUNT + 1 + x2] = (uint8_t)(cnt >> 8);
    if ((cnt & 0xFFFF) == 0) s[BR_FX_MOVER_DONE + y] = 1;                             // CF/F6D8-F6DE
    h->ascScrX[y + 8] = s[BR_FX_OBJ_X + x2]; h->ascScrY[y + 8] = s[BR_FX_OBJ_Y + x2];
  }
  (void)any; (void)tr;
}

// CT_BATTLE_ORBTRACE=1: the effect-object mover's arrays as the frame leaves them (after the tracks' visits, which is when the
// oracle's --monitor samples them), on every frame a scratch object is orbiting.
void battleOrbitTrace(CtBattleHost* h) {
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_ORBTRACE"); tr = (e && *e) ? 1 : 0; }
  if (!tr) return;
  const uint8_t* s = h->mem; int any = 0;
  for (int y = 0; y < 8; y++) if (s[BR_FX_MOVER_LIVE + y] && (s[BR_FX_OBJ_MOVER_MODE + y] == 3 || s[BR_FX_OBJ_MOVER_MODE + y] == 5)) any = 1;   // modes 3 and 5
  static int was = 0; if (!any && !was) return; was = any;
  if (any || was)
    fprintf(stderr, "orbit f%d A240=%02X%02X%02X%02X%02X%02X%02X%02X A250=%02X%02X%02X%02X%02X%02X%02X%02X AAA5=%02X%02X%02X%02X%02X%02X%02X%02X AAC3=%02X%02X%02X%02X%02X%02X%02X%02X A1E0=%02X%02X%02X%02X%02X%02X%02X%02X AA7F=%02X%02X%02X%02X%02X%02X%02X%02X AA92=%02X%02X%02X%02X%02X%02X%02X%02X A342=%02X%02X%02X%02X%02X%02X%02X%02X\n",
            h->frames, s[BR_FX_OBJ_X], s[BR_FX_OBJ_X + 2], s[BR_FX_OBJ_X + 4], s[BR_FX_OBJ_X + 6], s[BR_FX_OBJ_X + 8], s[BR_FX_OBJ_X + 10], s[BR_FX_OBJ_X + 12], s[BR_FX_OBJ_X + 14],
            s[BR_FX_OBJ_Y], s[BR_FX_OBJ_Y + 2], s[BR_FX_OBJ_Y + 4], s[BR_FX_OBJ_Y + 6], s[BR_FX_OBJ_Y + 8], s[BR_FX_OBJ_Y + 10], s[BR_FX_OBJ_Y + 12], s[BR_FX_OBJ_Y + 14],
            s[BR_FX_OBJ_ORBIT_ANGLE], s[BR_FX_OBJ_ORBIT_ANGLE + 1], s[BR_FX_OBJ_ORBIT_ANGLE + 2], s[BR_FX_OBJ_ORBIT_ANGLE + 3], s[BR_FX_OBJ_ORBIT_ANGLE + 4], s[BR_FX_OBJ_ORBIT_ANGLE + 5], s[BR_FX_OBJ_ORBIT_ANGLE + 6], s[BR_FX_OBJ_ORBIT_ANGLE + 7],
            s[BR_FX_ORBIT_COUNT], s[BR_FX_ORBIT_COUNT + 2], s[BR_FX_ORBIT_COUNT + 4], s[BR_FX_ORBIT_COUNT + 6], s[BR_FX_ORBIT_COUNT + 8], s[BR_FX_ORBIT_COUNT + 10], s[BR_FX_ORBIT_COUNT + 12], s[BR_FX_ORBIT_COUNT + 14],
            s[BR_FX_MOVER_DONE], s[BR_FX_MOVER_DONE + 1], s[BR_FX_MOVER_DONE + 2], s[BR_FX_MOVER_DONE + 3], s[BR_FX_MOVER_DONE + 4], s[BR_FX_MOVER_DONE + 5], s[BR_FX_MOVER_DONE + 6], s[BR_FX_MOVER_DONE + 7],
            s[BR_FX_ORBIT_CENTRE_X], s[BR_FX_ORBIT_CENTRE_X + 1], s[BR_FX_ORBIT_CENTRE_X + 2], s[BR_FX_ORBIT_CENTRE_X + 3], s[BR_FX_ORBIT_CENTRE_X + 4], s[BR_FX_ORBIT_CENTRE_X + 5], s[BR_FX_ORBIT_CENTRE_X + 6], s[BR_FX_ORBIT_CENTRE_X + 7],
            s[BR_FX_ORBIT_CENTRE_Y], s[BR_FX_ORBIT_CENTRE_Y + 1], s[BR_FX_ORBIT_CENTRE_Y + 2], s[BR_FX_ORBIT_CENTRE_Y + 3], s[BR_FX_ORBIT_CENTRE_Y + 4], s[BR_FX_ORBIT_CENTRE_Y + 5], s[BR_FX_ORBIT_CENTRE_Y + 6], s[BR_FX_ORBIT_CENTRE_Y + 7],
            s[BR_FX_MOVER_LIVE], s[BR_FX_MOVER_LIVE + 1], s[BR_FX_MOVER_LIVE + 2], s[BR_FX_MOVER_LIVE + 3], s[BR_FX_MOVER_LIVE + 4], s[BR_FX_MOVER_LIVE + 5], s[BR_FX_MOVER_LIVE + 6], s[BR_FX_MOVER_LIVE + 7]);
}

// CT_BATTLE_M4TRACE=1: the hop-slide movers' arrays as the frame leaves them, on every action frame -- the port's side of the
// cartridge's --monitor over $A240/$A250/$A1E0/$A342/$A878/$A9F4/$A998/$AAFC/$1D0C/$1D23/$A4AF/$A19D/$A86D/$A9DE/$AAF9/$5D9E.
void battleM4Trace(CtBattleHost* h) {
  static int tr = -1; if (tr < 0) { const char* e = getenv("CT_BATTLE_M4TRACE"); tr = (e && *e) ? 1 : 0; }
  if (!tr || !h->ascOn) return;
  const uint8_t* s = h->mem; char b[1024]; int n = 0;
  n += sprintf(b + n, "m4 f%d A240=", h->frames); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_OBJ_X + 2 * y]);
  n += sprintf(b + n, " A250="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_OBJ_Y + 2 * y]);
  n += sprintf(b + n, " A1E0="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_MOVER_DONE + y]);
  n += sprintf(b + n, " A342="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_MOVER_LIVE + y]);
  n += sprintf(b + n, " A878="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_OBJ_MOVER_MODE + y]);
  n += sprintf(b + n, " A9F4="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_HOP_PHASE + 2 * y]);
  n += sprintf(b + n, " A99A="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X%02X", s[BR_FX_HOP_HEIGHT + 2 + 4 * y], s[BR_FX_HOP_HEIGHT + 3 + 4 * y]);
  n += sprintf(b + n, " AAFC=%02X%02X AAFE=%02X%02X AAF9=%02X%02X 5D9E=%02X%02X", s[BR_ASC_D4_TIMER], s[BR_ASC_D4_TIMER + 1], s[BR_ASC_D5_TIMER], s[BR_ASC_D5_TIMER + 1], s[BR_HOP_MIDPOINT_X], s[BR_HOP_MIDPOINT_Y], s[BR_ASC_STORED_POINT], s[BR_ASC_STORED_POINT + 1]);
  n += sprintf(b + n, " LX="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", BT_LIVEX(h, c) & 0xFF);
  n += sprintf(b + n, " LY="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", BT_LIVEY(h, c) & 0xFF);
  n += sprintf(b + n, " A4AF="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", h->ascHopY[c] & 0xFF);
  n += sprintf(b + n, " A19D="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_MOVER_DONE + c]);
  n += sprintf(b + n, " A86D="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_MOVER_MODE + c]);
  n += sprintf(b + n, " A9DE="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_HOP_PHASE + 2 * c]);
  n += sprintf(b + n, " A337="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_MOVER_LIVE + c]);
  n += sprintf(b + n, " AB0B="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_MOVER_ARRIVAL_LATCH + y]);
  n += sprintf(b + n, " ABF6="); for (int y = 0; y < 8; y++) n += sprintf(b + n, "%02X", s[BR_FX_MOVER_STEPS_LEFT + y]);
  n += sprintf(b + n, " AB00="); for (int c = 0; c < 11; c++) n += sprintf(b + n, "%02X", s[BR_MOVER_ARRIVAL_LATCH + c]);
  fprintf(stderr, "%s\n", b);
}
// The tracks' movers tick before the script. In the ROM every mover mode is CF/EFAF (the NMI chain's CF/E748: the
// combatants 10..0 at CF/EFBD, the effect objects 7..0 at CF/EFED, gated by the moving flag $A337 / $A342 and the rate
// countdown $A2EB / $A2F6); it runs before the main loop's iteration and ignores the tracks' own gates (C1/4C07).
// battle_effect_orbit.md.
void battleAscMoverFrame(CtBattleHost* h, int rel, int tr) {
  for (int t = 0; t < 16; t++) {
    h->ascMvTicked[t] = 0;
    if (!h->ascLive[t]) continue;
    if (h->ascMvOn[t] || h->ascMvN[t] > 0) {                        // a slide: CF/F03E / CF/F087 | CF/F4B2 / CF/F503
      if (--h->ascDiv[t] > 0) continue;                             //   the divider (CF/EFC9 / CF/EFF9)
      h->ascDiv[t] = (h->ascRate[t] > 0) ? h->ascRate[t] : 1;       //   reload from $A2FE / $A309
      if (h->ascMvN[t] > 0) battleAscSlideStep(h, t);
      else if (h->ascHopOn[t]) {                                    //   the zero count's tick: CF/F18B `STZ $A4AF,X`
        int c = h->ascRole[t];
        if (c >= 0 && c < 11) h->ascHopY[c] = 0;
        h->ascHopOn[t] = 0;
      }
      h->ascMvTicked[t] = 1;
      if (h->ascMvN[t] <= 0) h->ascMvDone[t] = 1;                   //   the tick that ran the count out: $A19D / $A1E0
      continue;
    }
    if (h->ascFwdOn[t] && h->ascFwdN[t] > 0) {                      // a move-forward: CF/F194 | CF/F61F
      if (--h->ascDiv[t] > 0) continue;
      h->ascDiv[t] = (h->ascRate[t] > 0) ? h->ascRate[t] : 1;
      battleAscFwdService(h, t, rel, tr);
    }
  }
}
