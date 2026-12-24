// battle_pc.c - a PC's physical in a fight: the walk to the target and the bank-CE engage choreography, and the linear slide every move op shares.
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "battle_ram.h"
#include "romview.h"
#include "battle.h"
#include "rom_verify.h"
#include "rom_census.h"
#include "tables/battle_trig.h"  // ctBattleFaceTab
#include "battle_module.h"

// ---- PC attack route (battle_ai_interp.md sec. 11, 11b): the bank-CE engage choreography, on mvLive ----
// Op 0x18's walker (handler C1/542D -> shared tail C1/5437 -> arm C1/5480 / controller C1/54C1): the grid build and
// BFS flood C1/4A71 ($7CFD, backtrace C1/4B77), a segment's direction and track from the CC/F414.. tables, and the
// per-frame steps CF/EC78 from CC/F494/F594.
#define ROM_PCWALK_FORBID 0x0CF414u  /* [track] -> next segment's forbidden probe dir (no-backtrack) */
#define ROM_PCWALK_FACE   0x0CF434u  /* [track] -> the $96DB facing stamp (0 up/1 down/2 left/3 right) */
#define ROM_PCWALK_PROBE  0x0CF454u  /* [dir*8 +0/1/2] -> 2-ahead cell offsets: straight / diagL / diagR */
#define ROM_PCWALK_SIDE   0x0CF475u  /* [dir*8 +0/1] -> immediate side-cell offsets (variant choice) */
#define ROM_PCWALK_DX     0x0CF494u  /* [track*8+phase] -> per-frame X delta (signed) */
#define ROM_PCWALK_DY     0x0CF594u  /* [track*8+phase] -> per-frame Y delta (signed) */
// CC/F110, the walk grid: the arena image $7BFD copied to $7CFD (MVN), then 0x40 on the cell of every combatant whose
// `$96F5,Y` is set, Y = 0..10 -- or 3..13 when `$2989` bit 2 is set (CF121-CF12C): then the party's cells are not
// stamped and a PC walks through an ally's cell. The action loop rebuilds it every frame (C1/40C4, before the script
// C1/4BBE), and the physical verdict just before its anim choice (C1/4336 -> C1/49FF): both floods C1/4A71 start here.
void battleGridF110(const uint8_t* s, uint8_t* g) {
  memcpy(g, s + 0x7BFD, 256);                                       // CF110-CF11E MVN $7BFD -> $7CFD
  int y0 = (s[BR_BATTLE_FLAGS] & 0x04) ? 3 : 0;                              // CF121-CF12C
  for (int y = y0; y < y0 + 11; y++)                                // CF12E-CF153, $82 = 0B
    if (s[BR_PRESENT + y]) g[(s[BR_FOOT_Y + y] & 0xF0) | (s[BR_FOOT_X + y] >> 4)] = 0x40;
}
static int battlePcWalkCellOf(int x, int y) { return (y & 0xF0) | ((x >> 4) & 0x0F); }
// Build the walk grid + flood + backtrace (C1/4A71 + C1/4B77), then arm the walker (C1/5496-54BE).
void battlePcWalkArm(CtBattleHost* h, int cmb, int gx, int gy) {
  uint8_t* g = h->pcWalkGrid;
  const uint8_t* s = h->mem;
  battleGridF110(s, g);                                           // the action loop's grid (C1/40C4, every frame)
  int self = battlePcWalkCellOf(BT_LIVEX(h, cmb), BT_LIVEY(h, cmb));
  int goal = battlePcWalkCellOf(gx, gy);
  if (goal == self) goal = (goal - 0x10) & 0xFF;                  // degenerate same-cell (C1/4AA5)
  g[self] = 0x20; g[goal] = 0xFF;
  uint8_t cur[256], nxt[256]; int nc = 0, wave = 1, touched = 0;  // $7DFD/$7EFD frontier lists
  cur[0] = (uint8_t)self; nc = 1;
  static const int NB[4] = { -0x10, +0x10, -1, +1 };              // probe order up/down/left/right
  // One pass per wave $94 = 1..1E (C1/4ABA-4B4A). C1/4B4D tests the goal (`$92`) before the dry-frontier exit C1/4B66
  // (`INC $94 / CMP #1F`); a flood that runs out leaves `$92` = 80 (C1/4B71): no path, no backtrace, and the self mark
  // 0x20 stays. The arm (C1/5479-54A5) copies the grid whatever came out. battle_ai_interp.md, "Source notes".
  while (wave < 0x1F) {
    int nn = 0;
    for (int i = 0; i < nc; i++) {
      for (int k = 0; k < 4; k++) {
        int cell = (cur[i] + NB[k]) & 0xFF;
        uint8_t v = g[cell];
        if (v == 0) { g[cell] = (uint8_t)wave; nxt[nn++] = (uint8_t)cell; }
        else if (v == 0xFF) touched++;
      }
    }
    if (touched) break;                                           // C1/4B4D `LDA $92 / BNE` -> C1/4B77
    memcpy(cur, nxt, (size_t)nn); nc = nn; wave++;                // C1/4B51-4B66 (a dry list stays dry)
  }
  if (touched) g[self] = 0;                                       // C1/4B79: clear the self mark pre-backtrace
  // C1/4B7C backtrace: goal -> self down the waves. $94 is the touched pass's wave and is DECed once before the
  // first probe, so the first probe value = wave - 1 (the goal's neighbour of the last written wave).
  if (touched) { int c2 = goal;
    for (int w = wave - 1; w >= 0; w--) {
      int pick = (c2 + 1) & 0xFF;                                 // default = the right cell (C1/4BA7 idiom)
      for (int k = 0; k < 4; k++) {
        int cell = (c2 + NB[k]) & 0xFF;
        if (g[cell] == (uint8_t)w) { pick = cell; break; }
      }
      g[pick] |= 0xE0; c2 = pick;
    } }
  h->pcWalkActive = 1; h->pcWalkCmb0 = cmb;
  h->pcWalkCell = self; h->pcWalkForbid = -1; h->pcWalkCounter = -1;  // $A548=FF / $A500=FF (segment boundary)
  h->pcWalkTrack = 0;
  { static int rtOn = -1; if (rtOn < 0) { const char* t = getenv("CT_BATTLE_ROUTETRACE"); rtOn = (t && *t) ? 1 : 0; }
    if (rtOn) {
      fprintf(stderr, "pcroute ARM cmb=%d self=%02X goal=(%d,%d)->%02X wave=%d touched=%d\n",
              cmb, self, gx, gy, goal, wave, touched);
      for (int r2 = 0; r2 < 16; r2++) { fprintf(stderr, "  ");
        for (int c2 = 0; c2 < 16; c2++) fprintf(stderr, "%02X ", g[r2 * 16 + c2]);
        fprintf(stderr, "\n"); } } }
}
// One walker frame: the CF/EC78 stepper, then the C1/54C1 segment controller (the ROM's order).
// Returns 1 while walking, 0 the frame the walker stops (arrival).
int battlePcWalkTick(CtBattleHost* h) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!h->pcWalkActive || !rom) { h->pcWalkActive = 0; return 0; }
  int cmb = h->pcWalkCmb0;
  if (h->pcWalkCounter >= 0) {                                    // stepper: live += delta[track*8 + phase]
    int ph = 7 - h->pcWalkCounter;
    long ix = ROM_PCWALK_DX + (long)h->pcWalkTrack * 8 + ph, iy = ROM_PCWALK_DY + (long)h->pcWalkTrack * 8 + ph;
    if (ix < romLen && iy < romLen) {
      BT_LIVEX(h, cmb) = (BT_LIVEX(h, cmb) + battleS8(CtRomByte(rom, 0x400000L, (long)(ix)))) & 0xFF;
      BT_LIVEY(h, cmb) = (BT_LIVEY(h, cmb) + battleS8(CtRomByte(rom, 0x400000L, (long)(iy)))) & 0xFF;
      // The step is the frame service's (CF/EC9C-ECAF), done before the main loop's menu pass C1/40B6: the pass's copy of the feet has
      // it. The port steps here, in the track's visit, after the copy. Seen where a walker is still the chooser (a berserk).
      if (gPassFeetHost == h && gPassFeetFrame == h->frames) {
        gPassFeet[cmb] = (uint8_t)BT_LIVEX(h, cmb); gPassFeet[11 + cmb] = (uint8_t)BT_LIVEY(h, cmb);
      }
    }
    h->pcWalkCounter--;
    if (h->pcWalkCounter >= 0) return 1;                          // mid-segment: controller idles (C1/54C3 BMI)
  }
  if (h->pcWalkCounter >= 0) return 1;
  // segment controller (C1/54CB-155FC): reload + probe + choose (or stop)
  h->pcWalkCounter = 7;
  const uint8_t* g = h->pcWalkGrid;
  static const int NB[4] = { -0x10, +0x10, -1, +1 };
  int curc = h->pcWalkCell, dir = 3, adj = (curc + 1) & 0xFF;     // default = right (C1/15542 fall-through)
  for (int k = 0; k < 3; k++) {                                   // up/down/left tested; right is the default
    if (k == h->pcWalkForbid) continue;                           // $A548 no-backtrack skip
    int cell = (curc + NB[k]) & 0xFF;
    if ((g[cell] & 0xE0) == 0xE0) { dir = k; adj = cell; break; }
  }
  int stop = 0, variant = 0, newCell = adj;
  if (g[adj] == 0xFF) stop = 1;                                   // the chosen cell is the goal -> rest here
  else {
    int p1 = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_PROBE + dir * 8)))) & 0xFF;       // 2-ahead straight
    if (g[p1] == 0xFF) stop = 1;                                  // goal 2 ahead -> rest one clear cell away
    else if ((g[p1] & 0xE0) == 0xE0) variant = 0;                 // path continues straight
    else {
      int p2 = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_PROBE + dir * 8 + 1)))) & 0xFF; // 2-ahead diag-left
      if (g[p2] == 0xFF) stop = 1;
      else if ((g[p2] & 0xE0) == 0xE0) {
        int sd = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_SIDE + dir * 8)))) & 0xFF;    // the left side cell
        variant = (g[sd] & 0xE0) ? 3 : 1; newCell = p2;
      } else {
        int p3 = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_PROBE + dir * 8 + 2)))) & 0xFF; // 2-ahead diag-right
        if (g[p3] == 0xFF) stop = 1;
        else {
          int sd = (curc + battleS8(CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_SIDE + dir * 8 + 1)))) & 0xFF;
          variant = (g[sd] & 0xE0) ? 4 : 2; newCell = p3;         // C1/155AA fall-through (right-diag assumed)
        }
      }
    }
  }
  if (stop) { h->pcWalkActive = 0; return 0; }                    // C1/155FE: $A15B=0, the op completes
  h->pcWalkTrack = dir * 8 + variant;
  h->pcWalkForbid = CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_FORBID + h->pcWalkTrack));      // CC/F414 (0xFF pad -> effectively none)
  h->pcAtkApFac = CtRomByte(rom, 0x400000L, (long)(ROM_PCWALK_FACE + h->pcWalkTrack)) & 3;      // CC/F434 -> the $96DB facing stamp
  if (cmb < 3) BT_PCFACING(h, cmb) = h->pcAtkApFac;                 // CC/F434 -> $96DB,X of the walker (not seat 0)
  { static int ft = -1; if (ft < 0) { const char* t = getenv("CT_BATTLE_FACETRACE"); ft = (t && *t) ? 1 : 0; }
    if (ft) fprintf(stderr, "pcface WALK f%d fac=%d track=%d\n", h->frames, BT_PCFACING(h, 0), h->pcWalkTrack); }
  h->pcWalkCell = newCell;
  return 1;
}
void battlePcAtkArm(CtBattleHost* h) {
  h->pcAtkMvActive = 0; h->pcAtkMvArrived = 0; h->pcAtkMvReturning = 0; h->pcAtkMvCritLeap = 0;
  h->pcAtkMvCritAngle = 0; h->pcAtkMvCritPhase = 0; h->pcWalkActive = 0; h->pcAtkRetCount = 0;
  h->pcAtkApFac = -1; h->pcAtkAnchored = 0;
  h->pcAtkRetHold = 0; h->pcAtkSnapHold = 0;
  h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;                     // sec. 4: no arrival yet (the anchor)
  h->pcAtkRunCur = -1; h->pcAtkRunDwell = 0;                       // C1/4D64-4D69 seed: dwell 0 / cursor 0xFF
                                                                   //   -> the first tick publishes entry 0
  // A PC physical runs its own script (C1/442C loads it from CD/5EC6 + bank CE as C1/4617 loads a tech's; C1/4CA2
  // interprets it): battle_pc_physical_script.md. The route below runs only without a ROM. C1/4349 stages the weapon
  // for op 7C/7D: $A4E7 = $1C48[CC/F83F[$AE91]] = $1C48[5 * seat].
  h->actPhysScript = 0;
  if (h->actAttacker >= 0 && h->actAttacker < 3 && !h->actTechId && !h->actItemId && CtBattleRom(NULL)) {
    h->actPhysScript = 1;
    h->mem[BR_ATTACKER_WEAPON] = h->mem[BR_PC_WEAPON + 5 * h->actAttacker];         // C1/4341-4349
    return;
  }
  if (!h->mvInited || h->actAttacker != 0 || h->actTarget < 3 || h->actTarget >= 11) return;  // Crono physical only
  int hx = BT_LIVEX(h, 0), hy = BT_LIVEY(h, 0);                     // live foot at arm (knock displacement included)
  int vx = BT_LIVEX(h, h->actTarget), vy = BT_LIVEY(h, h->actTarget);  // victim foot
  h->pcAtkStartX = hx; h->pcAtkStartY = hy;
  { const uint8_t* r = h->mem + 0x29B0;                           // the $99AF/$99B2 staged home (seat 0):
    h->pcAtkHomeX = 16 * r[0] + r[2]; h->pcAtkHomeY = 16 * r[1] + r[3]; }  // = the staging record foot
  h->pcAtkArrX = hx; h->pcAtkArrY = hy;
  if (h->actCrit) {
    // Crit: the `1E 2B` super CE/D795 slides (speed 4) to resolver mode 0x28 = C1/780B's weighted point
    // (2*self + 6*victim) >> 3 (CC/FB7F idx 4), by the law every move op uses (C1/6299 -> CF/F113, battleSlideArmSteps);
    // the mm operand `02` only picks the Z-hop height $A4AF (CF/F130-F193). battle_crit_timeline.md, "Source notes".
    int gx = hx, gy = hy;
    { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      if (rom && 0x0CFB7FL + 9 < rl) {                             // CC/FB7F[4] = (2, 6)
        int wA = CtRomByte(rom, 0x400000L, (long)(0x0CFB7F + 8)), wB = CtRomByte(rom, 0x400000L, (long)(0x0CFB7F + 9));
        gx = ((wA * hx + wB * vx) >> 3) & 0xFF; gy = ((wA * hy + wB * vy) >> 3) & 0xFF;
      } }
    int stepX = 0, stepY = 0;
    int n = battleSlideArmSteps(hx, hy, gx, gy, 4, &stepX, &stepY);   // `0C` = speed 4 (CC/F4BC[4])
    int ax = hx, ay = hy;
    { int accX = 0, accY = 0;                                      // CF/F113 accumulator, seeded 0 (C1/63C9)
      for (int k = 0; k < n; k++) { accX = (accX + stepX) & 0xFFFF; accY = (accY + stepY) & 0xFFFF; }
      ax = (hx + (accX >> 8)) & 0xFF; ay = (hy + (accY >> 8)) & 0xFF; }
    // battle_crit_timeline.md sec. 5: the ROM has no bail-out for a zero-distance leap -- a 0-distance op-98
    // retires with $ABFE=0 steps and pops at once, so the arrival collapses to its floor and the
    // `98 02 19` + `1B 19` still execute (as positional no-ops).
    h->pcAtkMvCritLeap = 1; h->pcAtkMvCritAngle = battleAtan2(hx, hy, gx, gy); h->pcAtkMvCritPhase = 0;
    h->pcAtkCritN = n; h->pcAtkCritStepX = stepX; h->pcAtkCritStepY = stepY;
    h->pcAtkCritAccX = 0; h->pcAtkCritAccY = 0;
    h->pcAtkArrX = ax; h->pcAtkArrY = ay;
    h->pcAtkArrRel = CT_CRONO_CRIT_LEAP0 + n;                       // the slide's last step = the arrival frame
    h->pcAtkSnapHold = CT_CRONO_CRIT_SNAP_HOLD;                    // `1B 19` lands R+8 (sec. 5.5)
    h->pcAtkMvActive = 1; h->pcAtkAnchored = 1;
    return;
  }
  // Melee: the op-18 walker is not armed here. The ROM arms it at dispatch + CT_PC_ATK_ARM (`$A15B` 0 -> 1) after the
  // 21-frame pre-roll; battlePcAtkTick arms it on that frame so the run pose and the travel start together, as the
  // engage block (`02 06` + `18 03`) does.
  h->pcAtkMvActive = 1; h->pcAtkAnchored = 1;
}
// Tick the route one render frame (called from battleAdvanceAction while a Crono physical animates).
void battlePcAtkTick(CtBattleHost* h, int rel) {
  // CT_BATTLE_ROUTETRACE: per-frame live-foot trace of the PC attack route (walker/leap/return), to compare
  // against the oracle's $1D0C/$1D23 (sec. 11).
  static int rtOn = -1; if (rtOn < 0) { const char* t = getenv("CT_BATTLE_ROUTETRACE"); rtOn = (t && *t) ? 1 : 0; }
  if (rtOn && h->pcAtkMvActive)
    fprintf(stderr, "pcroute f%d rel=%d live=(%d,%d) walk=%d ctr=%d trk=%d cell=%02X arr=%d ret=%d cnt=%d\n",
            h->frames, rel, BT_LIVEX(h, 0), BT_LIVEY(h, 0), h->pcWalkActive, h->pcWalkCounter,
            h->pcWalkTrack, h->pcWalkCell & 0xFF, h->pcAtkMvArrived, h->pcAtkMvReturning, h->pcAtkRetCount);
  if (!h->pcAtkMvActive) return;
  if (h->pcAtkMvCritLeap && !h->pcAtkMvArrived) {                  // crit: the `98 02 28` slide (see the arm)
    if (rel < CT_CRONO_CRIT_LEAP0) return;                         //   hold home through the windup window
    h->pcAtkMvCritPhase++;
    if (h->pcAtkMvCritPhase <= h->pcAtkCritN) {                    //   one CF/F113 step per frame
      h->pcAtkCritAccX = (h->pcAtkCritAccX + h->pcAtkCritStepX) & 0xFFFF;
      h->pcAtkCritAccY = (h->pcAtkCritAccY + h->pcAtkCritStepY) & 0xFFFF;
    }
    BT_LIVEX(h, 0) = (h->pcAtkStartX + (h->pcAtkCritAccX >> 8)) & 0xFF;   // live = base + acc-hi (CF/F136)
    BT_LIVEY(h, 0) = (h->pcAtkStartY + (h->pcAtkCritAccY >> 8)) & 0xFF;
    if (abs(BT_LIVEX(h, 0) - h->pcAtkArrX) <= 2 && abs(BT_LIVEY(h, 0) - h->pcAtkArrY) <= 2) {
      BT_LIVEX(h, 0) = h->pcAtkArrX; BT_LIVEY(h, 0) = h->pcAtkArrY; h->pcAtkMvArrived = 1;
    }
    return;
  }
  if (!h->pcAtkMvArrived) {                                        // approach: the op-18 walker on the live foot
    // sec. 1.4/4: the engage block's `02 06` (run) + `18 03` (walk) arm at dispatch + CT_PC_ATK_ARM, after the
    // 21-frame pre-roll; before that frame Crono holds his idle at home ($A15B stays 0).
    if (rel < CT_PC_ATK_ARM) return;
    if (!h->pcWalkActive && rel == CT_PC_ATK_ARM) {                 //   arm frame: BFS + backtrace, no step yet
      battlePcWalkArm(h, 0, BT_LIVEX(h, h->actTarget), BT_LIVEY(h, h->actTarget));   // goal = the victim's live foot
      return;                                                      //   C1/54BE parks the arm frame (advance 0)
    }
    if (!h->pcWalkActive) return;                                  //   (defensive: never armed -> no travel)
    if (!battlePcWalkTick(h)) {                                    //   0 = the stop probe fired -> arrived
      h->pcAtkArrX = BT_LIVEX(h, 0); h->pcAtkArrY = BT_LIVEY(h, 0);
      h->pcAtkMvArrived = 1;
      h->pcAtkArrRel = rel;                                        //   the anchor (sec. 4: arrival = arm+1+8*segs)
      // the engage block's `72 0D` face-target after the walk (the strike aims at the victim)
      if (h->actTarget >= 0 && h->actTarget < 11)
        BT_PCFACING(h, 0) = ctBattleFaceTab[battleAtan2(BT_LIVEX(h, 0), BT_LIVEY(h, 0),
                                                     BT_LIVEX(h, h->actTarget), BT_LIVEY(h, h->actTarget)) & 0xFF];
      // sec. 6.5: the frozen span follows from the walk -- spanEnd = arrival + CT_PC_ATK_SPANEND. The walk length is
      // not known at dispatch, so the span is set here, on the arrival frame, before any rel >= spanRel test.
      h->actSpan = rel + CT_PC_ATK_SPANEND;
    }
    return;
  }
  // The return. Melee: `98 02 19` first travel frame at arrival + CT_PC_ATK_RET_STEP0 (the op is visited, and
  // parks, 2 frames earlier). Crit: the same op inside CE/D776, armed at A+92 with the first position change at
  // A+94 (battle_crit_timeline.md sec. 5.5), after the second slash at A+59.
  int arr = h->pcAtkArrRel >= 0 ? h->pcAtkArrRel : 0;
  int retRel = arr + (h->pcAtkMvCritLeap ? CT_CRONO_CRIT_RET_ARM : CT_PC_ATK_RET_STEP0);
  if (!h->pcAtkMvReturning && rel >= retRel) {                     // `98 02 19`: arm the home slide (op-98,
    h->pcAtkMvReturning = 1;                                      //   C1/6299 -> the C1/5135-family mover)
    h->pcAtkRetCount = battleSlideArmSteps(BT_LIVEX(h, 0), BT_LIVEY(h, 0),   // count = dominantDist/speed, and
                                           h->pcAtkHomeX, h->pcAtkHomeY,  //   step_axis = delta_axis/count
                                           4, &h->pcAtkRetStepX, &h->pcAtkRetStepY);   // (speed 4 from `0C`)
    h->pcAtkMvCritAngle = battleAtan2(BT_LIVEX(h, 0), BT_LIVEY(h, 0), h->pcAtkHomeX, h->pcAtkHomeY);
    h->pcAtkRetAccX = 0; h->pcAtkRetAccY = 0;                     // the F113 accumulators start at 0 (C1/63C9)
    h->pcAtkRetHold = h->pcAtkMvCritLeap ? CT_CRONO_CRIT_RET_GAP : 0;   // crit: arm A+92, first move A+94
    if (h->pcAtkRetCount <= 0) h->pcAtkRetEndRel = rel + h->pcAtkRetHold;  // zero-distance: R is the arm frame
  }
  if (h->pcAtkMvReturning) {
    if (h->pcAtkRetHold > 0) { h->pcAtkRetHold--; return; }        // the 2-frame arm->move gap (crit)
    if (h->pcAtkRetCount > 0) {                                    // the F113 apply: acc += speed*sin (full
      h->pcAtkRetCount--;                                          //   product), live += the hi-byte delta
      int ox = h->pcAtkRetAccX >> 8, oy = h->pcAtkRetAccY >> 8;
      h->pcAtkRetAccX = (h->pcAtkRetAccX + h->pcAtkRetStepX) & 0xFFFF;
      h->pcAtkRetAccY = (h->pcAtkRetAccY + h->pcAtkRetStepY) & 0xFFFF;
      BT_LIVEX(h, 0) = (BT_LIVEX(h, 0) + ((h->pcAtkRetAccX >> 8) - ox)) & 0xFF;
      BT_LIVEY(h, 0) = (BT_LIVEY(h, 0) + ((h->pcAtkRetAccY >> 8) - oy)) & 0xFF;
      if (h->pcAtkRetCount == 0) h->pcAtkRetEndRel = rel;           // R = the last travel frame (sec. 5.5)
    } else if (h->pcAtkRetEndRel >= 0 && rel < h->pcAtkRetEndRel + h->pcAtkSnapHold) {
      /* `1B 19` is held: the crit's snap lands R+8 (battle_crit_timeline.md sec. 5.5); melee snaps at once */
    } else {                                                       // `1B 19`: teleport-snap to the exact home
      BT_LIVEX(h, 0) = h->pcAtkHomeX; BT_LIVEY(h, 0) = h->pcAtkHomeY;
      h->pcAtkMvActive = 0;
    }
  }
}

void battlePcAtkRunTick(CtBattleHost* h) {
  if (--h->pcAtkRunDwell > 0) return;
  h->pcAtkRunCur++;
  if (CtBattlePcWinPose(0, CT_PC_ATK_WIN_RUN, h->pcAtkRunCur, 0) < 0) h->pcAtkRunCur = 0;   // 0xFF -> loop
  int d = CtBattlePcWinDwell(0, CT_PC_ATK_WIN_RUN, h->pcAtkRunCur);
  h->pcAtkRunDwell = (d > 0) ? d : 6;                           // ROM: 6 for every run entry (no ROM -> same)
}
// ---- The linear slide, shared by every move op (11/12/98/99/9A/9B; arm C1/6299 + C1/5135, apply CF/F113) ----
// C1/65BA normalises the unit step on the dominant axis ($A880/$A882), C1/630C count = dominant / speed (truncated,
// so a slide can stop short), C1/6331 steps *= speed, C1/63C9 seeds the accumulators 0. Returns the count; the steps
// are 16-bit two's complement. battle_tech_cyclone_choreography.md sec. 4.1/4.2 and "Source notes".
int battleSlideArmSteps(int lx, int ly, int gx, int gy, int speed, int* stepX, int* stepY) {
  int dx = (gx & 0xFF) - (lx & 0xFF), dy = (gy & 0xFF) - (ly & 0xFF);
  int ax = abs(dx) & 0xFF, ay = abs(dy) & 0xFF, sp = speed & 0xFF, ux, uy, dom;
  if (ax >= ay) { dom = ax; ux = 0x100; uy = ax ? (ay << 8) / ax : 0xFFFF; }   // C1/65FA-661F
  else          { dom = ay; uy = 0x100; ux = (ax << 8) / ay; }                 // C1/6624-6647
  if (dx < 0) ux = -ux;                                                        // C1/664A-665A
  if (dy < 0) uy = -uy;                                                        // C1/665D-666D
  *stepX = (ux * sp) & 0xFFFF; *stepY = (uy * sp) & 0xFFFF;                   // C1/6331-635C
  return sp ? dom / sp : 0;                                                    // C1/630C-6316
}
