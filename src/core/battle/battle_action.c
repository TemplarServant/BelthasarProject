// battle_action.c - an action from its dispatch to its tail.
#include "ai_ops.h"
#include "battle_ram.h"
#include "romview.h"
#include <stdlib.h>
#include <string.h>
#include <limits.h>
#include "battle_core_priv.h"

// The min-1 damage floor (battle_gato_moveset.md sec. C.1/F.1): C1/DCF0-DCF9 in the variance wrapper C1/DCB9, which
// both physical and tech damage go through. After the variance + bonus add, a damage of 0 becomes 1 (`LDX $AD89 /
// BNE keep ; INX / STX $AD89`); GATO's power-0 song gets its 1 here. It applies before the crit doubling (C1/ED9A).
int battleDamageFloor(int dmg) { return dmg < 1 ? 1 : dmg; }   // C1/DCF0-DCF9
// C1/C02A, the enemy damage-bonus scale. Entered with A 8-bit = the stat (high byte 0); `REP #20 / XBA` makes it
// v = stat << 8, then Y = (v>>2) - (v>>5) - (v>>6) - (v>>9) - (v>>10), and `AND #FF00 / XBA / STA $30` keeps the integer
// part. That is about stat/5 (0.200195), but kept as the shift chain: the truncation differs from `stat/5`.
// No borrow is possible (the subtrahends sum to ~0.05*v).
int battleEnemyBonusScale(int stat) {
  unsigned v = ((unsigned)(stat & 0xFF) << 8) & 0xFFFFu;          // 1C02C XBA
  unsigned y = ((v >> 2) - (v >> 5) - (v >> 6) - (v >> 9) - (v >> 10)) & 0xFFFFu;
  return (int)((y & 0xFF00u) >> 8);                                // 1C059 AND #FF00 / 1C05C XBA -> $30
}

// ---- Action feedback: the deferred action window (battle_actionfx.md item 1, part 2) ----
// On dispatch the damage is computed and a window opens ($95DB = 1); at the strike frame it applies; at the window end
// the actor's timer reloads (C1/BCEB) and $95DB clears. Offsets are render frames.
// ---- The arrival-anchored PC physical (disasm/notes/battle_pc_attack_sequencing.md sec. 4) ----
// Op 0x18 (walk to target) parks the CE script thread until the stop probe (C1/55FE -> C1/5603), so the constants
// below count from the arrival, except the first three (from dispatch). They are observed constants.
#define CT_PC_ACT_PREROLL     21  /* dispatch ($A013 <- 1) -> the first CE-script op advance (observed: 21, twice 22;
                                     the C1/4310 track-loader/sheet staging is the stage-1 streamer boundary) */
#define CT_ACT_PREROLL_ST3    33  /* ...and the pre-roll when the action's config asks for the third staging
                                     upload ($987C != #FF -> C1/4857 `JSL CD0018` runs). Observed (33, once 32).
                                     See battleActStage3. */
#define CT_PC_ATK_SWING_P0     3  /* arrival -> strike window entry 0 published (the `03 31` play-once arms at
                                     arrival+2, C1/4E22 $A124<-1) */
#define CT_PC_ATK_FLASH       19  /* arrival -> the victim block's `69 00` hurt flash on (CE/D428) */
#define CT_PC_ATK_POSE_RECOV  45  /* arrival -> recover window entry 1 published */
#define CT_PC_ATK_SETTLE       2  /* retEnd -> recover window entry 0 */
#define CT_PC_ATK_IDLE        19  /* retEnd -> the idle window resumes (fxAtkPose = -1) */
#define CT_CRONO_STRIKE    29   // rel: swing start -> strike (A2.1 A4 onset). Crono's physical uses CT_PC_ATK_FLASH;
                                //   this is the fallback when no arrival is known (pre-init host / un-armed route).
#define CT_MARLE_STRIKE    67   // rel: dispatch -> strike (battle_actionfx.md ADD-MA.4: frames 939 - 872 of its
                                //   capture); read only when no script runs the physical (no ROM image)
#define CT_CRONO_WINDOW    79   // rel: swing start -> snap to idle (A2.1), the animation length; the action window
                                //   itself is the longer $A013 span (sec. I, h->actSpan / CT_SPAN_*).
// ---- The crit is arrival-anchored too (disasm/notes/battle_crit_timeline.md sec. 5) ----
// Crono's crit runs the bank-CE base script CE/03CC (role-0 track CE/03DC): the leap `1E 2B` (CE/D795), two slashes,
// the return `1E 2A` (CE/D776). Offsets count from the leap arrival A = CT_CRONO_CRIT_LEAP0 + dom/4; R = the last
// return-travel frame. Only arrival-clock quantities may be written as A+N (the pose publications ride an anim clock
// that re-syncs at CE/03EB).
#define CT_CRONO_CRIT_STRIKE 20 // A -> beat-A strike (the screen wash peaks at A+22: this + the 2-frame render lag).
// GATO (A3.1, rear-up and claw swipe): the rear-up starts at dispatch (rel 0) and holds ~49 f; the flash lands on the
// target at rel 27; GATO returns to idle at rel 49. The host draws the held rear-up. Not ported: the claw-swipe tile
// stream (0x80-0x9F), the anim-engine boundary (only kf8's frame is baked).
#define CT_GATO_STRIKE     27   // rel: rear-up start -> flash on Crono (A3.1)
// ---- Victory celebration (battle_loop.md sec. K) ----
// A fixed hold (CT_BATTLE_VICTORY_CELEBRATE, battle.h: the ~203 f non-skippable minimum, pinned at 200) before the
// A-skippable results hold, then the ~11 f field handoff (C0:18C1 -> C0:A730 -> C0:3AB1). Its internal split is not
// ported; the host shows the results box after it.
#define CT_FX_FLASH_DUR    9    // hurt-flash render frames from the strike (P3: ~9 f)
// battle_polish3.md item 1: GATO's attack-B flurry flash belongs to the victim (the struck PC), which pulses pal4 6x,
// one pulse per fist. These mirror the flurry pose cadence (a 26-frame windup, then 6 cycles of 8-frame poses; the
// retired captured windows animeng_e4_gato.h held the same) and key on rel (frames - actStart).
#define CT_FLURRY_FLASH_WINDUP 26   // rel of the first fist (0..25 = idle-rest windup)
#define CT_FLURRY_FLASH_DWELL  8    // frames per pose (fist / retract half)
#define CT_FLURRY_FLASH_CYCLES 6    // fist<->retract cycles -> 6 flash pulses
#define CT_FLURRY_FLASH_DUR    7    // per-pulse flash frames (sec. 1.1: ~7 f on / ~9 f off over the 16 f period)
// (There is no knockback displacement: a struck PC is drawn at foot + its published pose record. fxKnockTarget
// remembers the struck combatant for the trace and the enemy hurt-pose arm.)
// battle_anim_polish2.md item 1: how long the struck enemy holds its hurt pose (GATO E3 0x0C). Observed ~15 f (one
// capture).
#define CT_ENEMY_HURT_POSE_F 15
// Completion model (battle_span_emergence.md sec. 0.2, sec. 5): span = WINDUP + POPUP (58) + TAIL, so the popup's
// birth = span_end - CT_FX_POPUP_LIFE - TAIL. Op 50 sets $A3D1 (C1:5AE3) and C1/5CE9 clears it 58 frames later; op 01
// (C1/4CF7) waits on it, then `INC $9876` (C1:4D00) ends C1/4090's wait: the tail, 5 f (PC) / 7 f (enemy). The drawn
// number ages over battlePopupLife() = 57 (D1/5E10's 56 steps + the birth), so it vanishes ~TAIL+1 frames before the
// HP write.
#define CT_FX_POPUP_LIFE  58   // the ShowDamage popup's $A3D1-nonzero lifetime (op-50 spawn -> C1/5CE9 reset)
#define CT_ACT_TAIL_PC     5   // EndTech($9876)->freeze-off($A013=0) handshake after the popup dies -- PC side
#define CT_ACT_TAIL_ENEMY  7   //   ...enemy side (sec. 0.2: tail 5 PC / 7 enemy)

static int battleFlashPal(int idx) {   // combatant -> its baked stance OBJ palette (battle_stance.md: pal5/6/1)
  return idx == 0 ? 5 : idx == 1 ? 6 : 1;   // Crono seat0 pal5 / Marle seat1 pal6 / enemy (GATO) pal1
}
// ---- The action pre-roll is the cost of the prologue's staging uploads (battle_enemy_anim_script.md) ----
// C1/4833: the uploads CD/0015 ($987A) and CD/002A ($987B) always, CD/0018 only with `$987C != FF` (C1/4850; FF from
// the dispatcher C1/431B unless a config record fills it). Pre-roll = 13 counted waits (C1/007E) + U, the sheets' DMA
// packets (CD/3ED2). Returns the ROM's $987C for the action in flight.
int battleActStage3(CtBattleHost* h) {
  long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
  if (!rom || !h->mem || h->actAttacker < 0) return 0xFF;
  const uint8_t* s = h->mem;
  long a = -1;
  if (!battleIsPc(h->actAttacker)) {
    // Enemy. A physical goes through C1/4497, whose two tables (CD/4926 for $AE93==0, CD/4F26 otherwise,
    // 6-byte records indexed by the enemy's own id out of $9853) write $987A/$987B and never $987C -- so a
    // physical always leaves it at the dispatcher's #FF. A tech reads the 7-byte CD/5526 record.
    if (!h->actIsTech) return 0xFF;
    a = (long)ROM_ENEMY_ACT_CFG + (long)s[BR_ACTION_ID] * 7 + 6;
  } else if (h->actItemId > 0) {
    a = (long)ROM_ITEM_ANIM_CFG + (long)(h->actItemId - 0xBC) * 7 + 6;   // C1/476F, sub*7
  } else if (h->actTechId > 0) {
    a = (long)ROM_PC_TEC_ANIM_CFG + (long)h->actTechId * 7 + 6;          // C1/45BB, id*7
  } else {
    // A PC physical stages the equipped weapon's sheet (C1/432C -> C1/49FF -> $CCF83F[$AE91] -> $1C48).
    // Not ported: that path; this reports FF, which every measured PC physical had (only the weapons of those
    // captures).
    return 0xFF;
  }
  // C1/4844-4855, the gate in front of the JSL CD/0018: `LDA $AE93 / CMP #37 / BEQ run / LDA $AE94 / BNE skip` -- the third
  // upload runs for action 37, or for a header whose $AE94 is 0 ($A0B3 = 40 then loads the header's word 2,
  // battleOpen409C).
  if (s[BR_ACTION_ID] != 0x37 && s[BR_ACTION_HDR_FLAGS] != 0) return 0xFF;
  return (a >= 0 && a < romLen) ? CtRomByte(rom, 0x400000L, (long)(a)) : 0xFF;
}
// U, counted (disasm/notes/sequence_table.md 11.10): CD/0015 -> CD/1323 = 5 frames, CD/002A -> CD/1314 = 3, and with
// `$987C != FF` (C1/4850) CD/0018 -> CD/0D28 -> CD/0EBD = 0 for the ids CD/0E9D clears (86, 7B..7F), else 8 + the wait.
// The effect load's palette wait (CD/0EFD-0F25): with sheets (CD/0E9D set), `$2A21` bit 0 -> CD/0E79 + `LDA #1F / JSR
// CD/3E3B` (31 frames), else `($2C66 | $2C67) & 04` -> CD/0E79 + `LDA #0F` (15), else neither (0F28). 0 = no CD/0E79.
int battleActLoadWait(CtBattleHost* h) {
  int st3 = battleActStage3(h);
  if (st3 == 0xFF || st3 == 0x86 || (st3 >= 0x7B && st3 <= 0x7F)) return 0;
  const uint8_t* s = h->mem;
  if (s[BR_BATTLE_FLAGS_3] & 0x01) return 31;                                      // CD/0F04-0F09
  if ((s[BR_FIELD_TM] | s[BR_FIELD_TM + 1]) & 0x04) return 15;                        // CD/0F16-0F25
  return 0;
}
int battleActPreroll(CtBattleHost* h) {
  if (h->actEndByScript) return CT_FLEE_ACT_PREROLL;
  int st3 = battleActStage3(h);
  int u = 5 + 3;                                                        // CD/0015 + CD/002A
  int noSheets = (st3 == 0x86 || (st3 >= 0x7B && st3 <= 0x7F));         // CD/0E9D clear -> CD/0F42..0F8E: no CD/3E75
  if (st3 != 0xFF && !noSheets) {
    u += 8;                                                             // 0F33, 0F3F, four sheets, the map's two: eight
                                                                        //   CD/3E75 waits
    u += battleActLoadWait(h);                                          // CD/0EFD-0F25: 31, 15 or none
  }
  return 13 + u;
}
// An action's frame whose wait is one of the C1/007E's that C1/10FA follows (C1/485B, 4864, 488D, the eight C1/4943,
// C1/40B0 and C1/40E1): from the first of the twelve waits to the first op (CT_FX_LOAD_TO_FIRST_OP) on, and not while
// a death routine runs (CD/0043's waits are CD/3E75). battle_menu_pass.md.
int battleWaitIsC110FA(CtBattleHost* h) {
  if (!h->actActive || !h->mem[BR_ACTION_ACTIVE] || h->dissolveRunning >= 0) return 0;
  return h->frames - h->actStart >= battleActPreroll(h) - CT_FX_LOAD_TO_FIRST_OP + 1;
}
// Crono's physical swing had a route of its own here: a captured trajectory (ctCronoAttackTraj) and an arrival-anchored
// ladder selecting the pose battleAttackRender drew, and the crit's double-slash ladder. It ran only for a seat-0
// physical with no script, and with a ROM image every PC physical runs its CE script on the interpreter (battlePcAtkArm,
// actPhysScript), which publishes the poses as for any tech; the game always has an image (the dump's or the ROM-free
// runtime's empty one). The route went with src/data/battle_anim.h (ROADMAP D7; battle_pc_physical_script.md): the
// swing's state stays at rest.
static void battleSkeleton(CtBattleHost* h, int rel) {
  (void)rel;
  h->fxAtkPal = -1; h->fxAtkDX = 0; h->fxAtkDY = 0; h->fxAtkPose = -1; h->critAnim = 0;
  h->fxAtkWin = -1; h->fxAtkEnt = 0;
}
// Stage the live positions at battle begin: $1D0C+cmb / $1D23+cmb = 16*rel + fine (the staged foot) for every present
// combatant and every PC seat, from the PC records $29B0+5*seat and the enemy records $29BF+12*slot. Also computes the
// per-combatant box half-extent and clears the mover state. Called once by CtBattleBegin after stageAll.
void battleMoveInit(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int i = 0; i < 8; i++) {
    BT_MVMODE(h, i) = 0xFF; BT_MVTARGET(h, i) = -1;   // $974A = FF at the boot (CC/E34E) until the walk's first commit
    BT_MVSAVEMODE(h, i) = 0; BT_MVRECX(h, i) = 0; BT_MVRECY(h, i) = 0;   // the settle/re-acquire pair
    BT_MVPHASE(h, i) = 0; BT_MVACTIVE(h, i) = 0; BT_MVWALKING(h, i) = 0;
    BT_MVSEGPERIOD(h, i) = 4; BT_MVPHASESTEP(h, i) = 1;      // overwritten below from the E4/F609 record byte (CC/EBCC-EBE0)
    BT_MVSEGCAD(h, i) = 4; BT_MVMODECAD(h, i) = 0x20;       // $9897 = 0x20 for every slot (CC/E3F6), re-staged per enemy below
    BT_MVMODERELOAD(h, i) = 0x20;                         //   with its own reload $989F (CC/EBF0-EBFA)
    h->aiTurnAdv[i] = 0;                                          // no action's step pending (C1/8E4A)
    BT_MVREQ(h, i) = 0; BT_ENFACINGPUB(h, i) = 0;                       // $5E0D / $96E9 zeroed by the boot wipe (CF/FB9A)
    for (int k = 0; k < 8; k++) { BT_IDLEPOSE(h, i, k) = 0; BT_IDLEDWELL(h, i, k) = 0; }   // $97D9/$9799: empty until
    BT_IDLETIMER(h, i) = (i < 4) ? 1 : 2;                            //   the first commit builds them (C1/33E1/33FD)
    BT_IDLECUR(h, i) = 0; BT_IDLEDEFER(h, i) = 0; h->idleDeathPose[i] = 0xFF;   // $9694 boot: CC/E2E8-E2FB (1,1,1,1,2,2,2,2)
    if (i < 3) {                                                  // the PC group's boot (C1/34CD-34D7 + the wipe)
      BT_PCTIMER(h, i) = 1 + i; BT_PCIDX(h, i) = 0; BT_PCPUB(h, i) = 0xFF; BT_PCWINLAST(h, i) = 0;
      BT_PCDEFER(h, i) = 0;
    }
    { const uint8_t* r = s + BR_ENEMY_STAGE_REC + i * 12;                     // $9907 boot publish = $A4DC = record +4
      BT_IDLEPUB(h, i) = 0xFF; gGatherGen[3 + i]++; }                //   CC/E366 FF; C1/34A7 publishes `$A4DC` = record +4 (CC/EA9E)
    BT_ENFACING(h, i) = 0;     // raw $96DE = zeroed at battle boot (CF:FB9A); only the aim sites stamp it
    h->mvFacing[i] = 1;   // $96DE default 1 = down/front, faces the party (battle_facing_engine.md sec. 2.6)
  }
  h->mvPendAtk = -1; h->mvPendTgt = -1; h->mvPendTech = 0; h->mvPendDecoded = 0;
  BT_PCAIMLATCH(h) = 0;                                               // $A098 (the boot wipe)
  // The other mover bytes ($9786, $98AF/$98B7, $99CF/$99D0, $9FF7, $A5CD, $A5F4, $A5FC/$A5FD, $A605..$A625, $9875) lie in
  // CF/FB92's range and are zeroed by battleBootWipe before stageAll, the ROM's order: wipe, then the loaders. The boot
  // never writes $9786/$98AF/$98B7 again; their first writer is a mode handler (C1/37B3-37D7).
  h->scanCur = 0; h->scanTotal = 0;                                // armed by battleCombatStart's boot block
  for (int i = 0; i < 8; i++) { BT_ENARRIVE(h, i) = 0; BT_MVREFX(h, i) = 0; BT_MVREFY(h, i) = 0; }
  // The arena collision grid (CC/E45E-E4B8, battle_ai_interp.md sec. 9): $7BFD[16x16] = the static border template
  // (rows 0-1/13-15 and cols 0-1/14-15 = 0xC0) OR'd with the field-projected planes: bit 7 of $2B23,X >> 1 (the
  // mover-solid window -> bit 6) | bit 7 of $2A23,X. $2A23/$2B23 are staged by the field transfer (the host).
  for (int X = 0; X < 256; X++) {
    int r = X >> 4, c2 = X & 15;
    uint8_t t = (r <= 1 || r >= 13 || c2 <= 1 || c2 >= 14) ? 0xC0 : 0x00;
    s[BR_ARENA_GRID + X] = (uint8_t)(t | ((s[BR_FIELD_WINDOW_SOLID_PLANE + X] & 0x80) >> 1) | (s[BR_FIELD_WINDOW_PROP_PLANE + X] & 0x80));
  }
  // CC/E4BA-E4C9: the Tech list's character rows $99E3 x $500 := 2900 (C1/0A88 writes them from the first open on).
  for (int i = 0; i < 0x500; i += 2) { s[BR_TECH_LIST_TEXT + i] = 0x00; s[BR_TECH_LIST_TEXT + 1 + i] = 0x29; }
  // CC/E4CB-E4FA, the same stager: the strip's text images cleared to 2900 -- $A6E1 x $180 (CC/E4CB) and $0CC0 x $4C0
  // (CC/E4DC, the text map's rows 1..19: the command level, then $0E40.. and the item list's $0E80..) -- and `LDA $D15800,X
  // / STA $0B40,X` for X < $180 (CC/E4ED): the frame rows start as the base.
  for (int i = 0; i < 0x180; i += 2) { s[BR_TECH_LIST_TEXT_POSTED + i] = 0x00; s[BR_TECH_LIST_TEXT_POSTED + 1 + i] = 0x29; }
  for (int i = 0; i < 0x4C0; i += 2) { s[BR_STRIP_TEXT + i] = 0x00; s[BR_STRIP_TEXT + 1 + i] = 0x29; }
  battleHudChromeBase(s);
  // CC/E4FC-E563: the message window's tilemap rows $7FFD.., and `$80FD,X := 29FF` for X = $C0..$1FE -- among them
  // $81BD..$81FC, the source of BG3 row 0 (CC/E0AF).
  battleMsgWindowImage(s);
  for (int cmb = 0; cmb < 11; cmb++) { BT_MVEXTENT(h, cmb) = 8; BT_MVEXTENTY(h, cmb) = 8; BT_LIVEX(h, cmb) = 0; BT_LIVEY(h, cmb) = 0; }
  for (int seat = 0; seat < 3; seat++) {                           // PCs: $29B0 + 5*seat -> foot
    const uint8_t* r = s + BR_PC_STAGE_REC + seat * 5;
    if (!battlePresent(s, seat)) {                                 // CC/E941-E95D stage an absent seat's foot too (8-bit):
      BT_LIVEX(h, seat) = (uint8_t)((r[0] << 4) + r[2]);            //   nothing moves it again, and program op AF (CD/20F3)
      BT_LIVEY(h, seat) = (uint8_t)((r[1] << 4) + r[3]);            //   reads it
      continue;
    }
    if (!battlePresent(s, seat)) {
      BT_LIVEX(h, seat) = (uint8_t)((r[0] << 4) + r[2]);
      BT_LIVEY(h, seat) = (uint8_t)((r[1] << 4) + r[3]);
      continue;
    }
    BT_LIVEX(h, seat) = 16 * r[0] + r[2]; BT_LIVEY(h, seat) = 16 * r[1] + r[3];
    BT_MVEXTENT(h, seat) = battleMoveExtent(seat, 0); BT_MVEXTENTY(h, seat) = battleMoveExtentY(seat, 0);
  }
  for (int slot = 0; slot < 8; slot++) {                           // enemies: $29BF + 12*slot -> foot
    int cmb = slot + 3;
    // CC/EA5B-EA67: `LDA $29C5,X / BPL` -- the record's id high byte is the only gate: a slot hidden at the start ($29C6
    // bit 7, an enemy that appears later) is loaded like the others, and its id word lands in $9853 for C1/4497.
    const uint8_t* r = s + BR_ENEMY_STAGE_REC + slot * 12;
    if (r[6] & 0x80) continue;                                     // an empty slot (id FFFF)
    BT_LIVEX(h, cmb) = 16 * r[0] + r[2]; BT_LIVEY(h, cmb) = 16 * r[1] + r[3];
    BT_MIRX(h, cmb) = BT_LIVEX(h, cmb); BT_MIRY(h, cmb) = BT_LIVEY(h, cmb);
    s[BR_HIDDEN + cmb] = (uint8_t)(r[7] & 0x80);                      // CC/EAB5-EABA `LDA $29C6,X / AND #80 / STA $9FF7,Y`:
                                                                   //   hidden from the start (out of the target lists)
    BT_MVEXTENT(h, cmb) = battleMoveExtent(cmb, r[5]);
    BT_MVEXTENTY(h, cmb) = battleMoveExtentY(cmb, r[5]);
    { const uint8_t* fer = CtBattleFieldEnemyRecs();               // E4/F600 + id*10, byte +9 (CC/EBCC-EBE0):
      int id = r[5];                                                 //   & 7 -> $98C2,Y the phase step per wrap,
      int b9 = fer ? fer[(size_t)id * 10 + 9] : 0x41;                //   >> 4 -> $9742,Y the reload, also seeded into
      BT_MVPHASESTEP(h, slot) = b9 & 7; BT_MVSEGPERIOD(h, slot) = b9 >> 4; //   $9819,Y (CC/EBE0). Hetake/Avian 0x41 = 4/+1,
      BT_MVSEGCAD(h, slot) = BT_MVSEGPERIOD(h, slot);                      //   Beetle 0x61 = 6/+1
      // CC/EBE3-EBFA: the handler pass's reload $989F,Y = CC/F544[((period >> 1) << 2) + (step >> 1)] and the counter
      // $9897,Y = it + $80 (the slot). CC/EBFD-EC0B: $9853,X / $9854,X = the enemy's id as a word (the loader's $8C,
      // zero-extended), which C1/4497 indexes by. battle_yakra.md.
      s[BR_ENEMY_ID_WORD + slot * 2] = (uint8_t)id; s[BR_ENEMY_ID_WORD + 1 + slot * 2] = r[6];   // $8C / $8D = the record's word (CC/EAD2)
      // CC/EC0B-EC1E, right after: `BNE ->EC21` (the id's high byte), `LDA $9853,X / CMP #D8 / BEQ / CMP #94 / BEQ / CMP #AD /
      // BNE ->EC21`, then `LDX $80 / INC $1D26,X`: these three enemies stand one pixel lower than their staged record.
      if (id == 0xD8 || id == 0x94 || id == 0xAD) { BT_LIVEY(h, cmb) = (BT_LIVEY(h, cmb) + 1) & 0xFF; BT_MIRY(h, cmb) = BT_LIVEY(h, cmb); }
      { long rl = 0; const uint8_t* crom = CtBattleRom(&rl);
        int ix = (((BT_MVSEGPERIOD(h, slot) >> 1) << 2) + (BT_MVPHASESTEP(h, slot) >> 1)) & 0xFF;
        int rel = (crom && rl > ROM_ENEMY_PASS_PERIOD + ix) ? CtRomByte(crom, 0x400000L, (long)(ROM_ENEMY_PASS_PERIOD + ix)) : 0x20;
        BT_MVMODERELOAD(h, slot) = rel;
        BT_MVMODECAD(h, slot) = (rel + slot) & 0xFF; }
      // CC/EB75-EB83, the same loader, byte +4: `LDA $E4F604,X / STA $9700,Y` (the staged flags byte) then `AND #80
      // / BEQ / STA $A5C5,Y / STA $A5D0,Y` -- bit 7 alone, into $A5C5+slot (never read) and $A5D0+slot = $A5CD+cmb,
      // the byte C1/28C2 reads to skip a body: the airborne Avian Chaos (id $19, byte +4 = C0) blocks nobody.
      // Bits 2, 3 and 5 are handled below.
      { int f4 = fer ? fer[(size_t)id * 10 + 4] : 0;
        s[BR_ENEMY_STAGE_FLAGS + slot] = (uint8_t)f4;
        if (f4 & 0x80) { s[BR_ENEMY_REC4_BIT7 + slot] = 0x80; s[BR_FRONT_ENTRY + cmb] = 0x80; }
        // CC/EB95-EBA3 `AND #20 / BEQ / LDA $80 / TAX / INC $A006,X` -- `$A003,cmb`, the flag C1/5B4D (the number's
        // origin, battlePopupOrigin) reads; then CC/EBB0-EBBE `LDA $E4F605,X / STA $970B,Y`, `LDA $E4F606,X / STA
        // $9716,Y` -- the offsets `$9708,cmb` / `$9713,cmb` it adds (and the hand's, CtBattleCursorOfs).
        if (f4 & 0x20) s[BR_POPUP_AT_CURSOR_OFFSET + cmb]++;   // (A FLAGGED ENEMY'S OWN OFFSET)
        if (fer) { s[BR_CURSOR_OFFSET_X + cmb] = fer[(size_t)id * 10 + 5]; s[BR_CURSOR_OFFSET_Y + cmb] = fer[(size_t)id * 10 + 6]; }
        // CC/EBA4-EBA9 `LDA $9700,Y / AND #04 / STA $A08F,Y` (no branch): `$A08C,cmb`, the part of the boss the arena is
        // (C1/5DEA, CD/0043's D0066 arm).
        s[BR_ARENA_PART + 3 + slot] = (uint8_t)(f4 & 0x04);
        // CC/EB86-EB92: `AND #08 / BEQ / INC $AA63 / LDA $80 / STA $A002` -- the boss whose parts move with it: the
        // count of flagged slots and the last one's slot, the master the link (CF/F9D3) carries the others from.
        if (f4 & 0x08) { s[BR_PART_LINK_COUNT]++; s[BR_LINK_MASTER_SLOT] = (uint8_t)slot; } } }
  }
  // CC/EC31-EC5D, after the eight slots: with `$AA63` set, every present enemy's offset from the master `$A002`:
  // `$AA64,X = $1D0F,X - $1D0F,master`, `$AA6C,X = $1D26,X - $1D26,master` for each `$96F8,X`.
  if (s[BR_PART_LINK_COUNT]) {
    int m = s[BR_LINK_MASTER_SLOT] & 7, mx = BT_LIVEX(h, m + 3), my = BT_LIVEY(h, m + 3);
    for (int x = 0; x < 8; x++)
      if (s[BR_PRESENT + 3 + x]) { s[BR_PART_LINK_DX + x] = (uint8_t)(BT_LIVEX(h, x + 3) - mx); s[BR_PART_LINK_DY + x] = (uint8_t)(BT_LIVEY(h, x + 3) - my); }
  }
  // CC/EC63-ECAF, after the eight slots: each enemy's id word $9853,Y (Y = 0..E step 2) against the records of E1:DE00
  // (`id word, kind word`, up to a negative id). Kind 3 -> `$80 = 1`, kind 4 -> `$82 = 4`, any other kind -> the 16-bit
  // `STA $99D2` (the boss's arena: $99D2 = the kind's low byte, $99D3 its high byte); then `$A0A7 |= $80`, `$A113 = $82`.
  { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    if (rom && rl > ROM_ENEMY_FIGHT_KINDS + 0x100) {
      int f80 = 0, f82 = 0;
      for (int y = 0; y < 16; y += 2) {
        int id = s[BR_ENEMY_ID_WORD + y] | (s[BR_ENEMY_ID_WORD + 1 + y] << 8);
        for (long x = ROM_ENEMY_FIGHT_KINDS; x + 3 < rl; x += 4) {
          int w = CtRomByte(rom, 0x400000L, (long)(x)) | (CtRomByte(rom, 0x400000L, (long)(x + 1)) << 8), k = CtRomByte(rom, 0x400000L, (long)(x + 2)) | (CtRomByte(rom, 0x400000L, (long)(x + 3)) << 8);
          if (w & 0x8000) break;                                     // CC/EC70 BMI
          if (w != id) continue;                                     // CC/EC72 CMP $9853,Y
          if (k == 3) f80 = 1;                                       // CC/EC7B-EC83
          else if (k == 4) f82 = 4;                                  // CC/EC87-EC8C
          else { s[BR_ARENA_KIND] = (uint8_t)k; s[BR_ARENA_CGRAM_FIRST] = (uint8_t)(k >> 8); }   // CC/EC90
        }
      }
      s[BR_CMD_VETO_FLAGS] |= (uint8_t)f80;                                     // CC/ECA5-ECAA
      s[BR_SLOT6_FOLLOWS_SLOT0] = (uint8_t)f82;                                      // CC/ECAD-ECAF
    } }
  for (int seat = 2; seat >= 0; seat--)                            // C1/350F-354A: `$94` = 2, 1, 0 (DEC $94 / BPL)
    { int fx[11], fy[11]; for (int c = 0; c < 11; c++) { fx[c] = BT_LIVEX(h, c); fy[c] = BT_LIVEY(h, c); }
      BT_PCFACING(h, seat) = battlePcScanFace(h, seat, fx, fy); }
  { static int ft = -1; if (ft < 0) { const char* t = getenv("CT_BATTLE_FACETRACE"); ft = (t && *t) ? 1 : 0; }
    if (ft) fprintf(stderr, "pcface ENTRY f%d fac=%d,%d,%d crono=(%d,%d) e0=(%d,%d)\n",
                    h->frames, BT_PCFACING(h, 0), BT_PCFACING(h, 1), BT_PCFACING(h, 2),
                    BT_LIVEX(h, 0), BT_LIVEY(h, 0), BT_LIVEX(h, 3), BT_LIVEY(h, 3)); }
  h->mvInited = 1;
}
// Open an action window: pick the target (a PC's target-selected slot; an enemy's AI decision,
// battle_interp_verify.md T1/P2.A), compute the deferred damage now (the RNG draws at dispatch, in order) and raise
// the action gate $95DB ($95D5 reads 0xFF through the span, an enemy's too, so no new turn opens while an action
// animates). The strike/apply and the timer reload are battleAdvanceAction's; a no-target dispatch just reloads.
// `reactive` = 1: the when-hit counter dispatch (block 2, cond 1F gated by battleAiRunReactive), independent of the
// ATB (battle_counter_gating.md sec. 3), so a reactive no-op must not touch the timer.
void battleOpenAction(CtBattleHost* h, int atk, int reactive) {
  uint8_t* s = h->mem;
  // An enemy's chaos/berserk turn is an ordinary turn (battle_status_pipeline.md S9.5): C1/8657-866E's `BIT #04` is the
  // counter path's test ($B3B7, battleCounterGates). What changes is the script, swapped by the eval's C1/B4AA (aiB4AA:
  // berserk -> CC/8D08, chaos -> CC/8D1E); a changed chaos bit makes C1/B0B6 put $B268,Y = FF, so the next turn's
  // C1/8D34 finds no section chosen and only runs the eval (battleAiTurn).
  int isTech = 0, tgt;
  if (battleIsPc(atk)) {
    tgt = battleSelectedEnemy(s);                                 // the target-selected slot $9614 (T3.3)
  } else if (reactive) {
    // Enemy, reactively: the counter battleCounterDecode decoded on the first free frame after the action (the ROM's
    // handler tail, C1/8686-8E15) opens its window now (C1/4058). The counter is timer-independent: the ATB is untouched.
    if (h->ctrPendSlot != atk - 3) return;
    tgt = h->ctrTgt; isTech = h->ctrIsTech;
    h->ctrPendSlot = -1;
    h->actCounter = 1;
  } else {
    // Enemy, on his ATB turn: C1/8CF9 runs the entry his pointer stands on (battleAiTurn).
    int id = s[battleBlock(atk) + 0], slot = atk - 3;
    int op = battleAiTurn(h, slot, &tgt);
    char evbuf[32];                                                   // id/slot-tagged trace (multi-enemy legibility)
    if (op == 0) {
      // A turn with no action (op 00's move, 0F's message, a pointer the eval did not commit). C1/84D9 reloads the
      // ATB as after any turn, and C1/881C's eval runs for him at the end of the same pass (battleSpanEndArm), which
      // commits the pointer the turn just stepped and pre-reads its entry (hetake_noop_latch.md).
      // The ROM runs that eval in the handler's tail after C1/883D and C1/B223; the port runs it here, ahead of them,
      // and tells the tail it ran (battleH12Tail's slot -2).
      int ran = s[BR_ENEMY_TURN_OP];
      // A message (CD/0033 from the handler: 0B 0C 0D 0F 11 14 ...) holds the turn inside its handler while CD/0295's box
      // runs -- its waits, then the step and this tail (battleThinkTick's enMsgHold). A message already up returns at once.
      if (h->aiTurnMsg) {
        int hold = battleNameBoxPost(h, h->aiTurnMsg);
        h->aiTurnMsg = 0;
        if (hold > 0) {
          h->enMsgHold[slot] = hold;
          snprintf(evbuf, sizeof evbuf, "enemy-message id%02X#%d", id, slot);
          battleTrace(h, evbuf); return;
        }
      }
      battleAtbLoad(s, atk); battleAtbRearm(s, atk);
      battleSpanEndArm(h, slot);
      snprintf(evbuf, sizeof evbuf, "%s id%02X#%d", ran == AIT_MESSAGE ? "enemy-message" : "enemy-noop", id, slot);
      battleTrace(h, evbuf); return;
    }
    // C1/8E47 JSR C1/AC57 at once (BT_AI_ACT_HDR: 07's arrival, 09, 0A, 10, 16): no C1/8DA4 -- no C1/ACF2 of the turn (the
    // handler wrote $AE90-$AE94 itself), no target re-check, no C1/D7C4 / C1/D8D1 decode; C1/4058 plays the header's class-2
    // script ($9877 = $AE93, C1/469A) and C1/AC85 -> C1/EC7F applies what the $B328 slots hold. Then the step.
    isTech = (op == AIT_TECH || op == BT_AI_ACT_HDR);
    // C1/8DA4-8DF8: the eval's target, unless it has left the roster ($AEFF = FF, written by C1/B279 at a death).
    // An enemy target (C1/8DBC-8DCF): no action and no step -- the move request goes to 04 and the eval runs again.
    // A PC target, or none (FF): a living PC at random -- `LDA #30 / JSR C1/AF22 / LSR x4` until $AEFF holds one
    // (C1/8DE4-8DF5); with no PC left (C1/8DD2-8DE1) the turn just returns.
    if (op != BT_AI_ACT_HDR && (tgt == 0xFF || s[BR_ROSTER_ID + tgt] == 0xFF)) {
      if (tgt != 0xFF && tgt >= 3) {
        // A tech's name box comes first: op 02's handler posts it (C1/9B35 JSL CD/0033) and CD/0295 waits it out inside
        // the handler; only then does C1/8D8B return into C1/8DA4 and C1/8DCF's JMP C1/8E78, so the header, the mode and
        // $B242 land on the box's last frame (enGoneHold, battleThinkTick).
        if (h->aiTurnMsg) {
          int hold = battleNameBoxPost(h, h->aiTurnMsg);
          h->aiTurnMsg = 0;
          if (hold > 0) {
            h->enMsgHold[slot] = hold; h->enGoneHold[slot] = 1;
            snprintf(evbuf, sizeof evbuf, "enemy-tgtgone-box id%02X#%d", id, slot);
            battleTrace(h, evbuf); return;
          }
        }
        battleAiActionHeader(s);                                       // C1/8DA4 JSR C1/ACF2 -- before the check: the
                                                                       //   header ($AE91-$AE93) stands with no action
        s[BR_TARGET_LIST] = s[BR_RESOLVED_TARGETS];                                         // C1/8DA8-8DAB
        BT_MVREQ(h, slot) = 0x04;                                         // C1/8DC5-8DC7 STA $5E0D,X
        s[BR_AI_REEVAL_MARK + slot] = 0xFF;                                       // C1/8DCA-8DCC STA $B242,X
        battleAtbLoad(s, atk); battleAtbRearm(s, atk);
        battleSpanEndArm(h, slot);                                     // (C1/881C's eval, ahead of the tail: see above)
        snprintf(evbuf, sizeof evbuf, "enemy-tgtgone id%02X#%d", id, slot);
        battleTrace(h, evbuf); return;
      }
      int anyPc = 0;
      for (int x = 0; x < 3; x++) if (s[BR_ROSTER_ID + x] != 0xFF) anyPc = 1;
      if (!anyPc) return;                                              // C1/8DE1 JMP C1/8EA6
      const uint8_t* rom = CtBattleRom(NULL);
      do { tgt = battleRng(s, rom, 0x2F) >> 4; } while (s[BR_ROSTER_ID + tgt] == 0xFF);   // C1/8DE4-8DF5
      // C1/8DF7-8DFF `TXA / STA $AD8E / TXA / STA $AECC / JSR C1/AD09`: the re-drawn PC is the victim list's first and the
      // mask `$AE95` the animation's roles come from (CC/F186: `$A017`). playthrough_leg_ledger.md, leg 29.
      s[BR_RESOLVED_TARGETS] = (uint8_t)tgt; s[BR_TARGET_LIST] = (uint8_t)tgt;               // (THE RE-DRAWN VICTIM)
      battleTargetMask(s);                                             // C1/8DFF JSR C1/AD09
    }
    // C1/8E09-8E26: the command is decoded (C1/D7C4 / C1/D8D1: its draws are taken), `$B242,X = FF` for the turn's
    // enemy ($AEC8), and then `LDA $AECB / BEQ C1/8E78`: a turn whose handler resolved no target -- the eval's list was
    // empty, so `$AD8E` read FF and C1/8DE4 drew a PC into `$AECC` only -- runs no action: no C1/AC57, no step of the
    // pointer (C1/8E57-8E72), only C1/8E78's tail (`STZ $B2B6,X`, FD/ACEE) and the ATB handler's reload and eval.
    // MEASURED on the rule's cartridge (leg 137p, the Laser Guards, f4846): C1/8E23 visited with `$AECB` = 00 after
    // the draws %30, %100, %13; C1/8E28 not visited; the eval's %100, %99 on the same frame; the gauges run on.
    if (op != BT_AI_ACT_HDR && s[BR_TARGET_COUNT] == 0) {
      battleAiActionHeader(s);                                         // C1/8DA4 JSR C1/ACF2
      s[BR_ENEMY_TURN_OP] = isTech ? AIT_TECH : AIT_ATTACK;            // (C1/8D7E's op, as battleArriveDecode)
      { int one = tgt; battleEnemyExecute(h, atk, 1, &one); }          // C1/8E09-8E18 the decode's draws
      s[BR_AI_REEVAL_MARK + slot] = 0xFF;                              // C1/8E1A-8E20 STA $B242,X
      s[BR_AI_EVALUATED + slot] = 0;                                            // C1/8E78-8E7D STZ $B2B6,X
      battleShowRecordsClear(s);                                       // C1/8E88 JSL FD/ACEE
      h->aiTurnMsg = 0;
      battleAtbLoad(s, atk); battleAtbRearm(s, atk);
      battleSpanEndArm(h, slot);                                       // C1/881C's eval, as the target-gone turn's
      snprintf(evbuf, sizeof evbuf, "enemy-notarget id%02X#%d", id, slot);
      battleTrace(h, evbuf); return;
    }
    h->aiTurnAdv[slot] = 1;                                            // C1/8E4A steps the entry when the action returns
  }
  if (tgt < 0) {
    if (battleIsPc(atk)) {                                      // degenerate no-target PC dispatch: still leave the
      battleQueueRemove(s, atk);                                //   queue + recompute $95D5; no window
      int nh = battleQueueHead(s); s[BR_CURRENT_CHOOSER] = (nh >= 0) ? (uint8_t)nh : 0xFF;
      battleTurnReturn85D1(h, atk);
    }
    if (!reactive) { battleAtbLoad(s, atk); battleAtbRearm(s, atk); }   // reactive: never touch the ATB
    return;
  }
  // Every non-reactive enemy action defers its window through the CT_BATTLE_ENEMY_THINK dispatch think; no arrival gate
  // and no walk are armed here (the movement program is battleSpanEndArm's cursor arm; battle_enemy_move_target.md,
  // battle_facing_engine.md). The reactive counter and PC actions open at once. One pending enemy dispatch at a time
  // (mvPendAtk); the acting enemy's mode handler holds while pending (battleMoveTick).
  if (!battleIsPc(atk) && !reactive && h->mvPendAtk < 0) {
    h->mvPendAtk = atk; h->mvPendTgt = tgt; h->mvPendTech = isTech;
    h->mvPendTgtN = (h->aiTurnTgtN >= 1 && h->aiTurnTgtN <= 8) ? h->aiTurnTgtN : 1;
    for (int i = 0; i < h->mvPendTgtN; i++) h->mvPendTgtList[i] = h->aiTurnTgtList[i];
    h->mvPendTgtList[0] = tgt;                                        // (C1/8DF8: a re-drawn PC replaces $AD8E's first)
    h->mvPendHdr = h->aiTurnHdr; h->mvPendAee3 = s[BR_ENEMY_TURN_OP];           // C1/AC57 at once (no C1/8DA4), and its $AEE3
    h->enThinkDelay[atk - 3] = CT_BATTLE_ENEMY_THINK;
    if (isTech && h->aiTurnMsg) h->enThinkDelay[atk - 3] += battleNameBoxPost(h, h->aiTurnMsg);   // C1/9B35, before C1/4058
    h->aiTurnMsg = 0;                                                 //   (0A's message too: C1/9D0E, before C1/AC57)
    if (h->enThinkDelay[atk - 3] == CT_BATTLE_ENEMY_THINK && !h->actActive) {   // no name: C1/8DA4 + C1/4058 this frame
      if (h->mvPendHdr) h->mvPendDecoded = 1;
      else { battleAiActionHeader(s); battleArriveDecode(h, atk); }
      battleOpenWipe(h); }
    battleTrace(h, "enemy-think"); return;                        // window opens after the think (battleThinkTick -> battleArrive)
  }
  // Tech damage (battle_gato_moveset.md sec. C): a type-0/power-0 tech has base 0, and the ROM's min-1 floor
  // (battleComputeTechDamage, C1/DCF0-DCF9) makes it deal 1 (GATO's song). An attack (0x01) uses the enemy
  // physical formula (type 4, C1/E27B).
  if (!reactive) { h->actCrit = 0; h->actMiss = 0; }   // (a counter's: set at its decode)
  if (!h->actOpenWiped) { s[BR_WALKERS_HELD]++; CtBattlePcLadderWipe(h); }  // C1/4058 INC $A0FD / CC/F06B at the open (C1/405B) --
  h->actOpenWiped = 0;                                              //   unless C1/4058 ran it two frames ago (battleOpenWipe)
  battleOpen409C(h);                                        // CC/F102 at C1/409C, before INC $A013
  battleOpenPass40A3(h);                                    // C1/40A3 JSR C1/10FA
  if (!reactive) h->actTechId = 0, h->actItemId = 0;              // this path is an enemy AI action / the
                                                                  //   degenerate PC dispatch: never a PC
                                                                  //   tech or item, so clear any leftover
                                                                  //   (battleDispatchScheduled owns those)
  // The co-actors. The PC physical's C1/BFC8 `LDA #FF / STA $AE97 / STA $AE98` clears them; an enemy's were cleared at
  // its turn's head (C1/8D1F, battleAiTurn) and its AI may since have stored a tech's co-actors there (C1/9A77, C1/A086,
  // C1/A2CE -- `STA $AE97` from $AECC after C1/AC14, aiTechCoTargets), which the open must keep: CC/F156 binds them as
  // roles 1/2.
  if (!reactive) {
  if (battleIsPc(atk)) { s[BR_COACTOR_SEAT] = 0xFF; s[BR_COACTOR_SEAT + 1] = 0xFF; }
  // An enemy tech runs the attack's pipeline on its class-2 header (C1/8E15 JSR C1/D7C4; see battleArrive).
  if (!battleIsPc(atk)) s[BR_ENEMY_TURN_OP] = isTech ? AIT_TECH : AIT_ATTACK;  // C1/8D7E, the turn's op
  battleShowRecordsClear(s);                                       // FD/ACEE at the enemy's command (C1/8835..)
  }
  if (reactive) { }                                                // (the counter's C1/8DA4-8E15 ran at its decode)
  else if (!battleIsPc(atk)) { int one = tgt; battleEnemyExecute(h, atk, 1, &one); }   // (no non-counter enemy opens here)
  else {
    s[BR_ACTION_KIND] = 1;                                                 // C1/BFDA-BFDC: the physical, before C1/D523 (D6AE)
    s[BR_OTHER_TARGETS_MASK] = s[BR_OTHER_TARGETS_MASK + 1] = 0;                                     // C1/BFBF-BFC2
    h->actValue  = battleComputeDamage(h, atk, &tgt);             // deferred damage (RNG advance $26 here) + crit roll
    h->actTgtN = 1; h->actTgtList[0] = tgt; h->actTgtVal[0] = h->actValue;
    h->actTgtApply[0] = 1;
    battleShowRecordsHits(h);                                      // its ShowDamage record (C1/DE6A / C1/E904)
  }
  h->actActive = 1; h->actAttacker = atk; h->actTarget = tgt;
  // (An enemy's attack does not turn it here: `$96DE,X` is written by the mover, C1/37EF, and by the attack's own script --
  //  the slides C1/6380 / C1/51A6, op 72 C1/600C, the drift C1/6B25. Atropos XR's 8B turns with its slide, 22 frames in.)
  battlePcAtkArm(h);                                            // arm Crono's physical approach mover (no-op for enemies)
  h->sfxAtkPosted = 0; h->actStart  = h->frames; h->actApplied = 0; h->popupSpawned = 0; h->ascLoaded = 0; h->actScriptEnd = 0;   // arm the late one-shot popup
  h->actSpan   = battleActionSpan(h, atk, isTech);                // per-attack $A013 span + mem[$9877] (once)
  battleFxStageCfg(h);                                            // C1/4693 / C1/45BB / C1/476F: $987A..$9886
  // Note: $95DB is the command sub-mode (0 command level / 1 Tech / 2 Item), not an action gate; the confirm clears
  // it and it stays 0 through the span. The action gate is $A013 (C1/40A6), set below.
  // The action window does not park $95D5 (battle_hud_render.md addendum 4 sec. H): a PC dispatch dequeues the
  // acting seat now and $95D5 moves to the next queue head, so the next chooser's command menu stays up during the
  // window. An enemy action leaves $95D5 untouched.
  if (battleIsPc(atk)) {
    battleQueueRemove(s, atk);                                  // leave the queue at dispatch
    int nh = battleQueueHead(s);
    s[BR_CURRENT_CHOOSER] = (nh >= 0) ? (uint8_t)nh : 0xFF;                 // $95D5 = the new queue head (0xFF iff empty)
  }
  h->menuPassHold = 0;                                          // the new action's loops pass again (C1/10FA)
  s[BR_ACTION_ACTIVE] = 1;   // C1/40A6 INC $A013: the action routine owns the frame, so the battle tick C1/10E3 does not
                   //   run and the whole ATB freezes for the span, in every ATB mode (battle_loop.md sec. E/F).
  battleRolesAtOpen(s);                                         // CC/F156 (see battleArrive's)
}
// The animate half (battle_confirm_queue.md sec. C.2): pop the oldest committed PC action and run the dispatch body
// battleOpenAction runs for a PC. The RNG damage draw happens here, at animate time, not at confirm time, as in the
// ROM. One action animates at a time: the committed action waits out the current freeze. The commit already
// dequeued and advanced $95D5, so this must not dequeue again.
#define CT_BATTLE_DISPATCH_LAT 5   // freeze end -> animate is 8 frames on the ROM (battle_pacing_v2.md fix D); the
                                   //   pop path contributes 3, so hold the remaining 5.
static int battleC1ActionRoles(CtBattleHost* h);   // C1/4093-40A6 + CC/F156 + C1/4310 (below)
void battleDispatchScheduled(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (h->demoDispatchAt >= 0) return;                           // the demo's synchronous C1/B967 owns the open (above)
  if (h->actActive || h->schedN <= 0) { h->schedDispatchDelay = CT_BATTLE_DISPATCH_LAT; return; }
  if (h->schedDispatchDelay > 0) { h->schedDispatchDelay--; return; }   // the executor-reach latency
  int atk = h->schedAtk[0], slot = h->schedTgtSlot[0], techId = h->schedTech[0];   // the committed tech id
  int itemId = h->schedItem[0], itemTgt = h->schedItemTgt[0];   // battle_item_slice.md: the committed item id + PC target
  int voidRec = h->schedVoid[0];
  for (int i = 1; i < h->schedN; i++) {                         // pop oldest (shift the FIFO down)
    h->schedAtk[i - 1] = h->schedAtk[i]; h->schedTgtSlot[i - 1] = h->schedTgtSlot[i]; h->schedTech[i - 1] = h->schedTech[i];
    h->schedItem[i - 1] = h->schedItem[i]; h->schedItemTgt[i - 1] = h->schedItemTgt[i]; h->schedVoid[i - 1] = h->schedVoid[i];
  }
  h->schedN--;
  if (!h->demoPass) {                                           // C1/859D-85AE: the confirm FIFO moves down (the demo
    s[BR_CONFIRM_FIFO] = s[BR_CONFIRM_FIFO + 1]; s[BR_CONFIRM_FIFO + 1] = s[BR_CONFIRM_FIFO + 2]; s[BR_CONFIRM_FIFO + 2] = 0xFF; s[BR_CONFIRM_FIFO_DEPTH]--;   //   popped its own, battleDemoTurn)
  }
  // An empty record (C1/85C2-85C8, `LDA $93EE,X / EOR $B188,X / BPL -> C1/860D`): the seat stays in the confirm FIFO
  // $99D4 when its command record is zeroed -- FD/A8FE (the sweep C1/883D: dead, berserk, stop, sleep, chaos) or a death --
  // and the executor pops it with nothing to run: that pass opens no action, the next command waits for the next odd pass.
  if (atk >= 0 && atk < 3) s[BR_CURRENT_ACTOR] = (uint8_t)atk;               // C1/8597-859A `LDA $99D4 / STA $B18B`: every pop,
                                                                   //   before C1/85B1's record test (an item's turn too)
  if (voidRec) { battleTrace(h, "sched-pop-empty"); return; }
  if (atk >= 0 && atk < 3) s[BR_CMD_RECORD + atk * 7] &= (uint8_t)~0x40;   // C1/B983-B988 `AND #BF`: confirmed (41) -> running (01)
  // C1/B9B8-BA30, the executor's own check before it runs a PC command: each participant -- the seat that confirmed and the
  // partners its record's byte 5 names (an F: none) -- through FD/A8A5; any one dead, berserk, stopped, asleep or in chaos
  // -> FD/A93C: FD/A8CE for each (the ATB starts over, the command and its item go back) and C1/BD6B, no action.
  if (atk >= 0 && atk < 3) {
    int cancel = 0, n5 = s[BR_CMD_RECORD + 5 + atk * 7];
    s[BR_CMD_OWNER_SEAT] = (uint8_t)atk;                           // C1/B9C1 `LDA $B18B / STA $B3F4`
    for (int k = 0; k < 3; k++) s[BR_CMD_PARTICIPANT_MARK + k] = k == atk || k == (n5 & 0x0F) || k == (n5 >> 4);   // C1/B9B8-B9F7
    for (int k = 0; k < 3; k++) cancel |= s[BR_CMD_PARTICIPANT_MARK + k] && battleDisabledA8B0(s, k);              // C1/B9FA-BA2A
    if (cancel) {
      for (int k = 0; k < 3; k++)                                  // FD/A93C -> FD/A8CE (the popped entry's item goes back)
        if (s[BR_CMD_PARTICIPANT_MARK + k]) battleTurnCancelEx(h, k, 0, k == atk ? itemId : 0);
      battleTurnReturn85D1(h, atk);                                // C1/BA30 -> C1/BD6B, back into C1/85D1
      battleTrace(h, "sched-cancel-disabled");
      return;
    }
  }
  // Resolve the target: an item heals a PC (the target-select result); a physical/tech hits the enemy slot captured
  // at confirm, re-validated alive.
  int tgt;
  if (itemId > 0 || (techId > 0 && itemTgt >= 0)) {            // item / PC-side tech: the PC captured at confirm
    // Keep the captured PC even if dead: Revive targets a fallen ally (battlePresent, not battleAlive;
    // battle_items_nonhp.md sec. 5). Fall back to the chooser only if absent.
    tgt = (itemTgt >= 0 && itemTgt < 3 && battlePresent(s, itemTgt)) ? itemTgt : atk;
    // C1/C1DD re-derives the target from the group at the dispatch (battle_target_select_pc_side.md sec. 0 law 11): a
    // one-PC group (00/80) whose target has fallen since the confirm, or a revive group (03) whose target is no longer
    // fallen, drops the action -- `$AF23 = 1`, no $A013 span, no effect, the item stays spent.
    { const uint8_t* rr = CtBattleRom(NULL);
      int grp = itemId > 0 ? (rr ? CtRomByte(rr, 0x400000L, (long)(ROM_ITEM_TGTGRP_TBL + (itemId - 0xBC))) : 0x80) : battleTechGroup(techId);
      int g = grp & 0x7F, fallen = (s[battleBlock(tgt) + 0x1D] & 0x80) != 0;
      if ((g == 0x00 && fallen) || (g == 0x03 && !fallen)) {
        s[BR_ACTION_NO_TARGET] = 1;
        battleAtbLoad(s, atk); battleAtbRearm(s, atk);
        battleCloseRecordsBCF8(h, atk);                          // C1/BB8B -> C1/BC5A -> C1/BCF8
        battleTurnReturn85D1(h, atk);
        battleTrace(h, "sched-drop-target");
        return;
      } }
  } else if (slot >= 0 && slot < 8 && s[BR_ENEMY_ALIVE_ID + slot] != 0xFF) tgt = 3 + slot;
  // A physical whose enemy died since the confirm keeps it here: C1/BFDF puts the committed seat in $AECC and C1/D523's
  // D63F re-validates it (battleComputeDamage) -- the hop through $AE6D, then a random living seat.
  else if (itemId == 0 && techId == 0 && slot >= 0 && slot < 8) tgt = 3 + slot;
  // A tech re-derives its target at C1/C1DD from its group (CC/1ACB & 7F, C1/C335's dispatch): the one-enemy groups 07,
  // 0B-0F, 12 and 1A take C1/C82D (C1/C427 / C1/C506) -- the committed seat $B2AE if present, else a random present seat
  // 3..$0A by C1/AF22 (the demo's first present one), $AF23 = 1 when none is (battlePcRetarget).
  else if (techId > 0 && slot >= 0 && slot < 8 && battleTechC82D(battleTechGroup(techId))) tgt = battlePcRetarget(h, 3 + slot);
  else tgt = battleFirstEnemy(s);
  if (tgt < 0) {                                                // degenerate: no enemy alive -> just reload the
    battleAtbLoad(s, atk); battleAtbRearm(s, atk);  //   timer (commit already dequeued)
    battleTurnReturn85D1(h, atk);
    return;
  }
  h->actCrit = 0; h->actMiss = 0;         // battle_crit/miss_evade.md: reset per dispatch (compute sets it)
  h->actTechId = techId; h->actItemId = itemId;                // 0/0 = physical; techId>0 = PC tech; itemId>0 = PC item
  h->actTgtN = 1;                                              // battle_multitarget.md: default single-target (the AoE tech branch expands it)
  const uint8_t* rom = CtBattleRom(NULL);
  int actor = atk;                                             // $AE91: the seat whose record carried the command...
  battleShowRecordsClear(s);                                   // FD/ACEE at the command (C1/BB29 / C1/BC56 / C1/C01D)
  if (itemId > 0) {
    // A PC item animates here (battle_item_slice.md sec. 3-5): no MP; $AE93 = the item id (C1/BB23, drives $9877 via
    // CD/5C26 in battleActionSpan); the heal is a negative delta staged in $B328, applied at span end by the curHP
    // writer and clamped to maxHP. The consume (DEC $1583) already happened at the target commit (sec. 2.5).
    s[BR_ACTION_ID] = (uint8_t)itemId;                               // $AE93 = item id
    s[BR_ACTION_HDR_FLAGS] = 0;                                             // C1/BB23 STZ $AE94 (C1/4844's upload gate reads it)
    { const uint8_t* rr = CtBattleRom(NULL);                   // C1/BABE JSR C1/C1DD: the victims from the item's group
      int grp = rr ? CtRomByte(rr, 0x400000L, (long)(ROM_ITEM_TGTGRP_TBL + (itemId - 0xBC))) : 0x80;   //   (CC/1BB5): one PC, or every seat (01)
      h->actTgtN = battleBuildHitSet(h, grp & 0x7F, tgt, h->actTgtList, 8); }
    // C1/BAC9-BB09: `$AE90 = $AE94 = 0`, `$AE92 = 03` (the item), `$AECC` = the victims (`$AECB` the count), then C1/AD09
    // ($AE95, the first's bit) and C1/AD35 ($AE99, the others') -- the masks CC/F186 turns into the roles $A017/$A018.
    s[BR_ACTION_HDR_BYTE0] = 0; s[BR_ACTION_HDR_FLAGS] = 0; s[BR_ACTION_KIND] = 3; s[BR_TARGET_COUNT] = 0;
    for (int x = 0; x < h->actTgtN && x < 11; x++) {
      if ((h->actTgtList[x] & 0xFF) == 0xFF) break;                 // BAEE-BB04
      s[BR_TARGET_LIST + x] = (uint8_t)h->actTgtList[x]; s[BR_TARGET_COUNT]++;
    }
    battleTargetMask(s);                                       // C1/BB06 JSR C1/AD09
    aiAD35(s, 0);                                              // C1/BB09 JSR C1/AD35
    h->actValue = battleComputeItemEffect(h, tgt, itemId);     // heal = negative delta (Tonic -50), staged $B328
  } else if (techId > 0) {
    // C1/BB66-BB6B, the tech arm of the PC command record's decode (the demo's battleDemoCommand runs the same bytes):
    // `LDA $B1FC / AND #FD / STA $B1FC` -- bit 1 is the one-victim latch an enemy's physical attack sets (AI op 01,
    // C1/99C2) and C1/D357 reads after every victim of a kind-3 damage loop. Left set, a multi-target tech stops at
    // its first victim.
    s[BR_FORMULA_FLAGS] &= (uint8_t)~0x02;
    // C1/BB85 `STA $B2AE` / C1/BB88 JSR C1/C1DD: the area pass runs before C1/BF79 (the MP, C1/D74F, the effect). A PC's
    // pass that finds nobody (`$99C0` = FFFF, C1/C659-C668) stages the action 7B / 7C / 7D instead (C1/C66A-C6A6, JSR
    // C1/AC57) and sets `$AF23` (C1/C72B), so C1/BB8B -> C1/BC5A: nothing is spent. battle_multitarget.md;
    // tools/caster_radius_dispatch_cmp.py compares it with the ROM.
    int areaRes = -1;
    { int area = (rom && techId < 0x75) ? CtRomByte(rom, 0x400000L, (long)((int)(ROM_TECH_TARGET_TBL + 1) + techId * 2)) : 0;
      int p0 = battleTechParticipantSeat(s, rom, techId, 0);
      if (area && tgt >= 3 && p0 >= 0 && p0 < 3) {
        s[BR_ACTION_TARGET] = (uint8_t)tgt;                                    // C1/BB85
        s[BR_ACTION_NO_TARGET] = 0;                                               // C1/C1DD STZ $AF23
        battleTechParticipants(s, rom, techId);                      // C1/C1E1 JSR C1/CB93
        battleTechCoActors(h, techId);                               // C1/C59A JSR C1/C74C: $02 / $AE97, $04 / $AE98
        areaRes = battleAreaC586(h, area, 0, p0, tgt);
        if (areaRes == 0 && s[BR_TARGET_CANDIDATES] == 0xFF && s[BR_TARGET_CANDIDATES + 1] == 0xFF && atk >= 0 && atk < 3) {   // C1/C659-C66F
          s[BR_ACTION_ACTOR] = (uint8_t)atk; s[BR_ACTION_KIND] = 2;                   // C1/C671-C676
          s[BR_ACTION_HDR_FLAGS] = 0; s[BR_PRIMARY_TARGET_MASK] = 0; s[BR_PRIMARY_TARGET_MASK + 1] = 0x10;            // C1/C679-C681
          s[BR_ACTION_ID] = (uint8_t)(!(s[BR_TECH_PARTICIPANTS + 2] & 0x80) ? 0x7D : s[BR_TECH_PARTICIPANTS + 1] != 0xFF ? 0x7C : 0x7B);   // C1/C684-C6A0
          h->actTechId = s[BR_ACTION_ID]; h->actItemId = 0; h->actTgtN = 0; h->actDropTech = techId;
          h->dispOpenPend = 1; h->dispActor = atk; h->dispTgt = -1; h->dispTech = s[BR_ACTION_ID]; h->dispItem = 0;
          if (getenv("CT_BATTLE_TRACE"))
            fprintf(stderr, "techempty f%d seat=%d tech=%02X area=%02X -> action %02X (C1/C66A -> C1/AC57, then C1/BC5A)\n",
                    h->frames, atk, techId, area, s[BR_ACTION_ID]);
          battleTrace(h, "sched-empty-area");
          return;                                                    // C1/AC57: C1/4058's waits, then C1/40A6
        }
        if (areaRes == 0) {                                          // C1/C723 -> C1/C72B with no action: C1/BC5A at once
          s[BR_ACTION_NO_TARGET] = 1;
          s[BR_CMD_RECORD + p0 * 7] = 0;                                    // C1/BDC7 STZ $0000,X: participant 0's record
          s[BR_CMD_PENDING + p0] = 0; battleAtbLoad(s, p0); battleAtbRearm(s, p0);   // C1/BDB3
          battleTechCoReloadBDB3(h, techId);
          battleTurnReturn85D1(h, atk);
          s[BR_PC_ACTION_OPEN] = 0;                                             // C1/BD6B
          battleTrace(h, "sched-drop-tech");
          return;
        }
      } }
    // C1/BF79 -> C1/D523 -> C1/D573 JSR C1/D74F: a locked participant ($A0D1, +1E bit 3) or one short of MP drops the
    // tech before anything is spent (C1/BBDC -> C1/BC5A: C1/BDB3's reloads, C1/BCF8's record clears) -- battleTechFeasibleD74F.
    if (battleTechFeasibleD74F(h, techId)) {
      s[BR_HIT_BY_STAGE] = s[BR_HIT_BY_STAGE + 1] = s[BR_HIT_BY_STAGE + 2] = s[BR_HIT_BY_STAGE + 3] = 0;         // C1/D742-D74B
      int p0 = battleTechParticipantSeat(s, rom, techId, 0);      // C1/BDB3: participant 0 ($B2EA's seat) --
      if (p0 < 0 || p0 > 2) p0 = atk;
      s[BR_CMD_PENDING + p0] = 0;                                         //   BDDE-BDE3
      battleAtbLoad(s, p0); battleAtbRearm(s, p0);                //   BDE6-BDEC ($AFAB = $B158, BD6F), BE2D-BE34
      s[BR_CMD_RECORD + p0 * 7] = 0;                                     //   BDC7 STZ $0000,X: participant 0's record
      battleTechCoReloadBDB3(h, techId);                          //   ...and the others
      battleTurnReturn85D1(h, atk);
      s[BR_PC_ACTION_OPEN] = 0;                                              // C1/BD6B (C1/BCF8's tail)
      if (getenv("CT_BATTLE_TRACE"))
        fprintf(stderr, "techdrop f%d seat=%d tech=%02X B3C8=FF lock=%02X%02X%02X (C1/D74F -> C1/BC5A)\n", h->frames, atk,
                techId, s[BR_SEAT_LOCKED], s[BR_SEAT_LOCKED + 1], s[BR_SEAT_LOCKED + 2]);
      battleTrace(h, "sched-drop-tech");
      return;
    }
    // A PC tech animates here (battle_tech_slice.md sec. 3): MP is spent at animate time, not at the confirm; $AE93 =
    // the tech id (queue $93F4 -> $AE93 -> $9877 via CD/45A6). Every participant pays its own effect's cost (C1/CB48 +
    // C1/CC71, battleTechSpendMp); C1/CC89 is a plain 16-bit SBC, and the menu's grey rule keeps it from going under.
    battleTechSpendMp(h, techId);
    battleTechCoActors(h, techId);                             // C1/C76F/C77F: $AE97/$AE98 = the co-actors' seats
    // For a tech, C1/BB9A-BBA1 `LDA $B2EA / TAX / LDA $B1BE,X / STA $AE91`: the actor is participant 0's seat
    // (CC/249F[group*3] through the charId -> seat map $B1BE), whoever confirmed.
    { int p0 = battleTechParticipantSeat(s, rom, techId, 0); if (p0 >= 0) actor = p0; }
    s[BR_ACTION_ID] = (uint8_t)techId;                              // $AE93 = tech id (drives $9877 in battleActionSpan)
    // A multi-victim tech computes damage per victim, each with its own variance draw (C1/D221's `DEC $AD8D` loop;
    // battle_multitarget.md sec. 4c). A single-enemy tech gets a one-victim set from battleBuildHitSet.
    h->actTgtN = 0;
    { int grp = battleTechGroup(techId);
      // C1/C1DD's PC arm: the tech's area byte CC/1ACC[id * 2] ($0C) runs the area pass C1/C586 at the dispatch, on that
      // frame's positions (battleAreaC586); C1/C7A7 centres a radius on the action's target, C1/C78D on the caster. A shape
      // the pass does not port leaves the group's own set. battle_multitarget.md.
      { int area = (rom && techId < 0x75) ? CtRomByte(rom, 0x400000L, (long)(0x0C1ACC + techId * 2)) : 0;
        if (h->actTgtN == 0 && area && tgt >= 3 && actor >= 0 && actor < 3 &&
            (areaRes >= 0 ? areaRes : battleAreaC586(h, area, 0, actor, tgt)) == 1) {   // (the pass above, before C1/BF79)
          s[BR_ACTION_TARGET] = (uint8_t)tgt;                                  // C1/C74C's $06: the ROM's $B2AE is the target
          for (int x = 0; x < 0x0B && h->actTgtN < 8; x++) {
            int v = s[BR_RESOLVED_TARGETS + x];
            if (v == 0xFF) break;
            h->actTgtList[h->actTgtN++] = v;
          }
        } }
      if (h->actTgtN == 0) h->actTgtN = battleBuildHitSet(h, grp, tgt, h->actTgtList, 8); }
    // C1/BB93-BBD1: `$AE90 = $AE94 = 0`, the victims C1/C1DD left in $AD8E copied to $AECC ($AECB counts them, up to $AD8D or
    // an FF), then C1/AD09 ($AE95, the first's bit) and C1/AD35 ($AE99, the others') -- before C1/BF79.
    s[BR_ACTION_HDR_BYTE0] = 0; s[BR_ACTION_HDR_FLAGS] = 0; s[BR_TARGET_COUNT] = 0;
    for (int x = 0; x < h->actTgtN && x < 11; x++) {
      if ((h->actTgtList[x] & 0xFF) == 0xFF) break;                 // BBB6-BBBB
      s[BR_TARGET_LIST + x] = (uint8_t)h->actTgtList[x]; s[BR_TARGET_COUNT]++;       // BBBD-BBC1
    }
    battleTargetMask(s);                                       // C1/BBCE JSR C1/AD09
    aiAD35(s, 0);                                              // C1/BBD1 JSR C1/AD35
    battleTechExecute(h, techId);                              // C1/D523: every effect, its kind, victims last-first
    h->actValue  = h->actTgtVal[0];                            // primary (single-victim readers: popup/flash/HUD)
    // a tech whose every victim missed (or met nothing to hit) is a miss for the presentation's single-victim readers
    { int any = 0; for (int vi = 0; vi < h->actTgtN; vi++) any |= h->actTgtApply[vi];
      h->actMiss = (!any && h->actTgtN == 1 && s[BR_POPUP_REC_KIND + h->actTgtList[0] * 4] == 5); }   // set 0's kind 5 (C1/E8E2)
  } else {
    // C1/BFDF-BFF0: `$AECC = $AD8E` (the target), `$AD8D = $AECB = 1`, C1/AD09 ($AE95), `STA $AE94` (0: AD09's TDC).
    if (itemId == 0) {
      s[BR_ACTION_KIND] = 1;                                           // C1/BFDA-BFDC, before C1/D523 reads it (D6AE)
      s[BR_OTHER_TARGETS_MASK] = s[BR_OTHER_TARGETS_MASK + 1] = 0;                               // C1/BFBF-BFC2 `STZ $AE99 / STZ $AE9A`: no other victims
      s[BR_TARGET_LIST] = (uint8_t)tgt; s[BR_RESOLVED_TARGET_COUNT] = 1; s[BR_TARGET_COUNT] = 1;
      battleTargetMask(s);
      s[BR_ACTION_HDR_FLAGS] = 0;
    }
    h->actValue  = battleComputeDamage(h, atk, &tgt);           // RNG draw here (animate time) + crit roll
  }
  if (h->actTgtN <= 1) { h->actTgtN = 1; h->actTgtList[0] = tgt; h->actTgtVal[0] = h->actValue; }  // single-target normalize (item/physical/Ice)
  if (techId == 0) h->actTgtApply[0] = 1;                      // physical / item: the one victim (a miss is actMiss)
  if (itemId == 0 && techId == 0) battleShowRecordsHits(h);    // the item and the tech staged their own records
  s[BR_ACTION_ACTOR] = (uint8_t)actor;                                  // C1/BBA1 (tech) -- the physical's own $AE91 is the seat
  if (techId > 0) s[BR_ACTION_KIND] = 2; else if (itemId == 0) s[BR_ACTION_KIND] = 1; else s[BR_ACTION_KIND] = 3;   // C1/BBA4-BBA6 (tech: 2) / C1/BFDA-BFDC (physical: 1) / C1/BB15 (item: 3)
  // C1/B967 is done with the command; C1/4058's two waits come next (battleThinkTick), then C1/40A6 opens it. (The demo's
  // synchronous dispatch opens at once: its caller already waited them out, battleCommitDemoTech.)
  h->dispOpenPend = 1; h->dispActor = actor; h->dispTgt = tgt; h->dispTech = techId; h->dispItem = itemId;
}

// C1/40A6 -- the decoded command opens: `INC $A013` after C1/4058's two waits (C1/405F, C1/40A0), the window, its span.
void battleDispatchOpen(CtBattleHost* h) {
  uint8_t* s = h->mem;
  if (!h->dispOpenPend) return;
  h->dispOpenPend = 0;
  int actor = h->dispActor, tgt = h->dispTgt, techId = h->dispTech, itemId = h->dispItem;
  if (!h->actOpenWiped) { s[BR_WALKERS_HELD]++; CtBattlePcLadderWipe(h); }   // C1/4058-405B at the open, the PC dispatch path --
  h->actOpenWiped = 0;                                         //   unless C1/4058 ran it two frames ago (battleOpenWipe)
  battleOpen409C(h);                                   // CC/F102 at C1/409C, before INC $A013
  battleOpenPass40A3(h);                               // C1/40A3 JSR C1/10FA (before the window is the port's)
  h->actActive = 1; h->actAttacker = actor; h->actTarget = tgt;
  if (h->actDropTech) {                                        // C1/C66A's action 7B-7D (the empty area pass): C1/40A6 on the
    battleC1ActionRoles(h);                                    //   header C1/C66A wrote -- the roles and CD/45A6[$AE93], as
    h->actAttacker = s[BR_ACTION_ROLES]; h->actTarget = (s[BR_ACTION_ROLES + 3] & 0x80) ? -1 : s[BR_ACTION_ROLES + 3];   // the status timers' 7F opens
    h->actIsTech = 1; h->actTechId = s[BR_ACTION_ID]; h->actItemId = 0; h->actPhysScript = 0;
    h->actCrit = 0; h->actMiss = 0; h->actValue = 0;
    h->actTgtN = 1; h->actTgtList[0] = h->actTarget; h->actTgtVal[0] = 0; h->actTgtApply[0] = 0;
    h->actApplied = 1; h->popupSpawned = 1; h->sfxAtkPosted = 2;
    h->pcAtkAnchored = 0; h->pcAtkMvActive = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;
    h->actStart = h->frames; h->actSpan = 0x7FFF; h->actEndByScript = 0; h->actScriptEnd = 0; h->actEndRel = 0;
    h->actEndHold = 0; h->ascLoaded = 0;
    battleTrace(h, "pc-act-empty-area");
    return;
  }
  if (techId == 0 && itemId == 0) battlePcAtkArm(h);           // physical: the op-18 engage walk (battlePcAtkArm)
  else { h->pcAtkAnchored = 0; h->pcAtkMvActive = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1; h->actPhysScript = 0; }
  h->sfxAtkPosted = 0; h->actStart  = h->frames; h->actApplied = 0; h->popupSpawned = 0; h->ascLoaded = 0; h->actScriptEnd = 0;
  h->actSpan   = battleActionSpan(h, actor, techId > 0);       // $9877 + $A013 span (item route if actItemId>0, else
                                                               //   PC tech if techId>0, else physical)
  battleFxStageCfg(h);                                         // C1/4693 / C1/45BB / C1/476F: $987A..$9886
  // $95DB is the command sub-mode, not an action gate (see battleOpenAction).
  s[BR_ACTION_ACTIVE] = 1;                                                // action freeze on (C1/40A6): the committed action animates
  battleRolesAtOpen(s);                                         // CC/F156 (see battleOpenAction's)
  const char* ev = itemId > 0 ? "pc-act-item" : techId > 0 ? "pc-act-tech" : "pc-act";
  if (techId > 0 && getenv("CT_BATTLE_TRACE"))                 // the whole tech dispatch in one greppable line
    fprintf(stderr, "techact: seat=%d tech=%02X tgt=%d n=%d dmg=%d mp=%d/%d/%d 9877=%02X span=%d demo=%d\n",
            actor, techId, tgt, h->actTgtN, h->actValue,
            s[BR_COMBATANT_BLOCK + 7] | (s[BR_COMBATANT_BLOCK + 8] << 8), s[BR_COMBATANT_BLOCK + 135] | (s[BR_COMBATANT_BLOCK + 136] << 8), s[BR_COMBATANT_BLOCK + 263] | (s[BR_COMBATANT_BLOCK + 264] << 8),
            s[BR_ANIM_SELECTOR], h->actSpan, h->demoPass);
  battleTrace(h, ev);                                          // the scheduled action now animates
  if (itemId > 0) battleItemTrace(h, ev); else if (techId > 0) battleTechTrace(h, ev, actor);
}

// The counter's decode: C1/8686-8E15 -- the walk and turn (battleCounterTurn), C1/8DA4's target check and C1/ACF2, C1/8E15's
// effect -- run on the first frame the engine is free after the action, as the ROM runs them in the action's handler tail
// (the handler holds the main loop until the counter's window opens). Returns 0 for no counter.
static int battleCounterDecodeRest(CtBattleHost* h, int slot, int op, int tgt);
static int battleCounterDecode(CtBattleHost* h, int slot) {
  uint8_t* s = h->mem; int atk = slot + 3, tgt = -1;
  // The loop's gates for this victim (C1/8694-8704), after the handler's sweep C1/8626 has run. A fallen one ($AEFF FF)
  // counters only when its block 2 opens with condition 20, and is listed again for it (86BC-86C3 `$AF02,X := $AF0D,X`):
  // its block 2 then sees itself on the roster -- tech 7F's own-side group (CC/86C9 = 01, C1/C37B) finds it. Then C1/86FF
  // `LDA $5E4B,X / BIT #8F` (stop, lock, chaos, sleep, blind) -> C1/8809, no counter.
  { long romLen = 0; const uint8_t* rom = CtBattleRom(&romLen);
    if (s[BR_ROSTER_ID + atk] == 0xFF) {
      int fid = s[BR_STAGED_ID + atk];
      long p = rom ? aiFlat(CtRomByte(rom, 0x400000L, (long)(ROM_AI_PTR_TABLE + fid * 2)) | (CtRomByte(rom, 0x400000L, (long)(ROM_AI_PTR_TABLE + fid * 2 + 1)) << 8)) : 0;
      for (int g = 0; rom && g < 0x2000 && p < romLen && CtRomByte(rom, 0x400000L, (long)(p)) != 0xFF; p++, g++) {}   // C1/B488: block 2
      if (!rom || p + 1 >= romLen || CtRomByte(rom, 0x400000L, (long)(p + 1)) != AIC_SELF_DYING) return 0;  // 86B4-86C8
      s[BR_ENEMY_ALIVE_ID + slot] = s[BR_ENEMY_ID + slot];                           // 86BC-86C3
    }
    if (s[battleBlock(atk) + 0x1E] & 0x8F) return 0; }               // C1/86FF-8704
  int id = s[battleBlock(atk) + 0];
  int prevMsg = h->aiTurnMsg;                                      // (a section that commits runs C1/8CF9, which sets it:
  h->aiTurnMsg = 0;                                                //  only this counter's own message may post below)
  int op = battleCounterTurn(h, h->enCounterK[slot], atk, h->enCounterBy[slot], &tgt);   // C1/8686-87FB
  char evbuf[32];
  if (op == 0) {                                                   // no section held, or one with no action (a message)
    // A section with a message and no action (op 0B/0C/0D... with $B3C7, $B3B8 = 2) is the turn's "step alone" inside
    // C1/8CF9 -- CD/0033's box runs there, so the loop waits it out before its next victim (or C1/881C).
    if (h->aiTurnMsg) {
      int hold = battleNameBoxPost(h, h->aiTurnMsg);
      h->aiTurnMsg = 0;
      if (hold > 0) {
        h->ctrMsgHold = hold; h->ctrMsgSlot = slot; h->ctrMsgOp = 0; h->ctrMsgTgt = tgt;
        snprintf(evbuf, sizeof evbuf, "counter-msg id%02X#%d", id, slot);
        battleTrace(h, evbuf); return 2;
      }
    } else h->aiTurnMsg = prevMsg;
    // C1/8780 `JSR C1/8CF9` returned with no action: C1/8787 `JSR C1/B223` all the same -- the sweep takes the fallen
    // enemy 86C3 listed again off the roster (C1/B2C3) on this frame, before C1/881C's scan and eval. MEASURED, the
    // ending's leg e13 (f13782): `$AF06` DE by C1:86C6, FF by C1:B2C3; the port's stayed DE through the death routine and
    // C1/8C09 then chose the survivor's section with its partner still listed. (The seats were swept at C1/8626.)
    battleDeadFlagSweep(h, 3, LL_CONT_H12);
    snprintf(evbuf, sizeof evbuf, "counter-nofire id%02X#%d", id, slot);
    battleTrace(h, evbuf); return 0;
  }
  // A tech's name box comes first, inside op 02's handler (C1/9B35 JSL CD/0033, CD/0295's waits), and only then C1/8D8B
  // returns into C1/8DA4 -- as on a turn.
  if (h->aiTurnMsg && (op == AIT_TECH || op == BT_AI_ACT_HDR)) {
    int hold = battleNameBoxPost(h, h->aiTurnMsg);
    h->aiTurnMsg = 0;
    if (hold > 0) {
      h->ctrMsgHold = hold; h->ctrMsgSlot = slot; h->ctrMsgOp = op; h->ctrMsgTgt = tgt;
      snprintf(evbuf, sizeof evbuf, "counter-box id%02X#%d", id, slot);
      battleTrace(h, evbuf); return 2;
    }
  }
  h->aiTurnMsg = 0;
  return battleCounterDecodeRest(h, slot, op, tgt);
}
// ...C1/8DA4-8E15, the counter's decode after its handler (and its name box) returned. Returns 0 for no counter.
static int battleCounterDecodeRest(CtBattleHost* h, int slot, int op, int tgt) {
  uint8_t* s = h->mem; int atk = slot + 3, id = s[battleBlock(atk) + 0];
  char evbuf[32];
  int isTech = (op == AIT_TECH || op == BT_AI_ACT_HDR);
  // C1/8DA4-8DF8 inside the counter's C1/8CF9, as on a turn: a target that has left the roster -- an enemy: no action;
  // a PC: a living PC at random (`LDA #30 / JSR C1/AF22 / LSR x4`).
  if (op != BT_AI_ACT_HDR && (tgt < 0 || tgt == 0xFF || s[BR_ROSTER_ID + tgt] == 0xFF)) {
    int anyPc = 0;
    for (int x = 0; x < 3; x++) if (s[BR_ROSTER_ID + x] != 0xFF) anyPc = 1;
    if ((tgt >= 3 && tgt != 0xFF) || !anyPc) {
      snprintf(evbuf, sizeof evbuf, "counter-tgtgone id%02X#%d", id, slot);
      battleTrace(h, evbuf); return 0;
    }
    const uint8_t* rom = CtBattleRom(NULL);
    do { tgt = battleRng(s, rom, 0x2F) >> 4; } while (s[BR_ROSTER_ID + tgt] == 0xFF);
  }
  if (op == BT_AI_ACT_HDR) { h->aiTurnTgtN = 1; h->aiTurnTgtList[0] = tgt; }
  h->actCrit = 0; h->actMiss = 0;
  h->actTechId = 0; h->actItemId = 0;
  // C1/8D93-8D9E: `$B3B8 = 1` -> JMP C1/8E47 (JSR C1/AC57 at once) -- the counter's C1/8CF9 takes the turn's branch: no
  // C1/8DA4 (no C1/ACF2 header, no C1/8E15 effect), so no hit roll and no value; $AEE3 stays the handler's op, as
  // battleArrive's hdr arm keeps it (e.g. a counter that transforms the enemy and carries its HP).
  if (op == BT_AI_ACT_HDR) {
    h->actValue = 0;
    h->actTgtN = 1; h->actTgtList[0] = tgt; h->actTgtVal[0] = 0; h->actTgtApply[0] = 0;
    h->ctrTgt = tgt; h->ctrIsTech = isTech;
    return 1;
  }
  // No co-actor clear here: C1/8CF9's only `STA $AE97 / STA $AE98` is its head, C1/8D1F-8D24 (battleAiTurn, which the
  // counter's turn ran), and the handler between may have stored a tech's co-actors, which 8DA4-8E15 keep.
  battleAiActionHeader(s);                                         // C1/8DA4 JSR C1/ACF2
  s[BR_ENEMY_TURN_OP] = isTech ? AIT_TECH : AIT_ATTACK;                      // C1/8D7E, the turn's op
  battleShowRecordsClear(s);                                       // FD/ACEE
  { int list[8], n = h->aiTurnTgtN;                                // C1/8E15 on the turn's victim list (C1/C1DD for a
    if (n < 1 || n > 8) n = 1;                                     //   tech: action 76's group 08 is every PC), its first
    for (int i = 0; i < n; i++) list[i] = h->aiTurnTgtList[i];    //   the C1/8DF8 re-draw
    list[0] = tgt;
    battleEnemyExecute(h, atk, n, list); }
  h->ctrTgt = tgt; h->ctrIsTech = isTech;
  return 1;
}
// Drain the reactive when-hit counter countdowns (disasm/notes/battle_counter_gating.md and its "Source notes"): on
// expiry the enemy's block 2 is dispatched via battleOpenAction(reactive = 1). Held while the engine is busy
// (actActive); one dispatch per hit.
// `decodeOnly`: the close's own pass -- the counters an action provoked are decided in its handler's tail
// C1/8671-8819, before C1/881C's death scan (battleDeathScanNext).
// battleCounterLoopReturn: the loop's last victim done with no action of its own, the handler returns into the loop --
// C1/8120's head on this frame, as after an action's end.
static void battleCounterLoopReturn(CtBattleHost* h) {
  if (battleCounterPhase(h) || h->mem[BR_ACTION_ACTIVE] || battleThinkPending(h) || h->demoDispatchAt >= 0) return;
  h->iterPh = 0; h->mem[BR_GROUP_UPLOAD_REQ] = 0;
  battleIterHead(h);
}
static void battleLoopSweep8809(CtBattleHost* h) { h->ctrLoopDue = 0; battleDisabledSweepB575(h); }   // C1/8809, the end of a list entry
// The loop C1/867E-8819 runs C1/8809 `JSR C1/B575` once for each of the eight entries of the list, after the entry's counter if
// it has one: a seat an action left unable to choose loses its pending turn here. An entry that is nobody to counter does only
// that, so the sweep is due at once unless the list's first entry is armed; then it comes at that victim's end
// (battleReactiveCounterTick, battleTurnTail). Not before the sweep C1/8626 and the scan C1/863D have returned.
void battleLoopSweepDue(CtBattleHost* h) {
  if (!h->ctrLoopDue || h->llSeat >= 0 || gEarlyScan || h->actCounter || h->ctrPendSlot >= 0 || h->ctrMsgHold > 0) return;
  if (h->ctrLoopDue != 2)
    for (int k = 0; k < 8; k++) if (h->enCounterDelay[k] > 0 && h->enCounterK[k] == 0) return;
  battleLoopSweep8809(h);
}
void battleReactiveCounterTick(CtBattleHost* h, int decodeOnly) {
  uint8_t* s = h->mem;
  battleLoopSweepDue(h);
  for (int slot = 0; slot < 8; slot++) {
    if (h->enCounterDelay[slot] <= 0) continue;
    if (decodeOnly && (h->ctrMsgHold > 0 || h->ctrPendSlot >= 0)) return;
    if (h->actActive) continue;                                   // engine busy -> hold the countdown (fire when free)
    // No position gate: the dispatch is independent of where the enemy stands (battle_ai_interp.md sec. 11).
    int cmb = slot + 3;
    if (h->ctrMsgHold > 0) {                                      // a counter's name box (CD/0295) -- its decode waits
      if (h->ctrMsgSlot != slot || h->ctrDecodeF == h->frames) continue;
      if (h->nameBoxT >= 0) battleNameBoxFrame(h);
      if (--h->ctrMsgHold > 0) continue;
      if (h->ctrMsgOp && battleCounterDecodeRest(h, slot, h->ctrMsgOp, h->ctrMsgTgt)) {   // the box done, then the same
        h->ctrPendSlot = slot; battleOpenWipe(h); continue; }                             //   C1/4058 (below)
      h->enCounterDelay[slot] = 0;                                // (its target left, or a message alone: C1/881C as below)
      // A message alone: CD/0295 returned this frame and the loop's head runs here (the enemy-message-end's own rule), so
      // the idle tick's frame A is the next frame and its first ATB pass the one after.
      if (!h->ctrMsgOp) h->msgHoldEndF = h->frames;
      battleLoopSweep8809(h);
      int more = 0;
      for (int k2 = 0; k2 < 8; k2++) if (h->enCounterDelay[k2] > 0) more = 1;
      if (!more) battleTail881C(h);
      battleCounterLoopReturn(h);
      continue;
    }
    if (h->ctrPendSlot < 0) {                                     // the next counter in the victim list's order ($B315)
      int best = -1;
      for (int k2 = 0; k2 < 8; k2++)
        if (h->enCounterDelay[k2] > 0 && (best < 0 || h->enCounterK[k2] < h->enCounterK[best])) best = k2;
      if (best != slot) continue;
      if (h->enCounterWait[slot] > 0) { if (!decodeOnly) h->enCounterWait[slot]--; continue; }
      // No alive test: the loop takes a fallen enemy for its block 2's condition 20 (C1/8694-86C6 and C1/86FF are the
      // decode's own gates).
      int dec = battleCounterDecode(h, slot);
      if (dec == 2) { h->ctrDecodeF = h->frames; continue; }      // its name box first (ctrMsgHold)
      if (!dec) {
        h->enCounterDelay[slot] = 0;
        battleLoopSweep8809(h);
        // C1/87FE-8826: the loop's last victim done (C1/880C-8814), C1/881C `JSR C1/AC5E / STZ $B2C0 / LDA $24 / BNE /
        // JSR C1/8C09` -- the eval of every slot whose $B2B6 is 0 runs after the counters, a counter that took no action
        // included, with its RNG draws (C1/AF22).
        int more = 0;
        for (int k2 = 0; k2 < 8; k2++) if (h->enCounterDelay[k2] > 0) more = 1;
        if (!more) battleTail881C(h);
        if (!decodeOnly) battleCounterLoopReturn(h);              // (the close's own pass: its head is the close's)
        continue;
      }
      h->ctrPendSlot = slot; h->ctrDecodeF = h->frames;          // decoded: its window opens on the countdown,
      // ...and C1/4058 runs on this frame: `INC $A0FD / JSL CC/F06B` (CC/F0E6 restarts `$9931`, the phase of the counter's
      // C1/10FA menu passes), then its two waits (C1/405F, C1/40A0) before C1/40A6. battle_counter_gating.md.
      battleOpenWipe(h);
      continue;                                                   //   from the next frame (C1/4058's two waits)
    }
    if (decodeOnly || h->ctrPendSlot != slot || h->ctrDecodeF == h->frames) continue;
    if (--h->enCounterDelay[slot] > 0) continue;                  // still counting down (about 4 render frames)
    // C1/40A3's C1/10FA -> CD/0009: the provoking action's effect program torn down inside the open (CD/0453's frames,
    // the main tick holding this loop), and `INC $A013` the frame after its last.
    // C1/40A3's pass comes first; when CD/0009 then enters CD/0453 (CD/04C4) its CD/04DB -- the frame's step -- is not
    // reached (leg 65 f37944's window: C1:40A3, CD:04C4, CD:0453, no CD:04DF).
    battleOpenPass40A3Pass(h);
    if (battleFxTeardownAtOpen(h)) { gTypeStepDue = 0; h->enCounterDelay[slot] = 1; continue; }
    battleOpenAction(h, cmb, 1);                                  // the decoded counter's window (C1/4058)
  }
}
int battleThinkPending(const CtBattleHost* h) {            // a turn is inside C1/4058 (no iteration runs)
  if (h->pcThinkDelay > 0) return 1;                               //   a PC's committed command too (C1/B967 -> C1/4058)
  for (int slot = 0; slot < 8; slot++) if (h->enThinkDelay[slot] > 0) return 1;
  for (int slot = 0; slot < 8; slot++) if (h->enMsgHold[slot] > 0) return 1;   // ...or a turn inside its message's CD/0295
  if (h->stActOpenAt >= 0) return 1;                              // ...or a status timer's action 7F (C1/895B -> C1/4058)
  if (h->llSeat >= 0) return 1;                                   // ...or the sweep C1/B223 stopped on a lifeline revive
  if (h->cmdMsgT >= 0) return 1;                                  // ...or a PC tech's command waits in its message (C1/BC21)
  if (h->ctrPendSlot >= 0) return 1;                              // ...or a counter decoded in the handler's tail (C1/8780)
  if (battleCounterPhase(h)) return 1;                            // ...or the counter loop C1/8671-881C, armed to its last turn
  return 0;
}
// Drain the enemy think handshake (battle_pacing_v2.md fix B), the idle between ready and the action window opening;
// on expiry battleArrive opens the deferred dispatch. Held while another window animates.
void battleThinkTick(CtBattleHost* h) {
  if (h->pcThinkDelay > 0 && !h->actActive && h->ctrPendSlot < 0) {   // C1/B967 -> C1/4058 for a PC's committed command:
    if (h->pcThinkDelay == CT_BATTLE_ENEMY_THINK) h->mem[BR_GROUP_UPLOAD_REQ] = 0;   //   C1/4062 STZ $E5 after C1/405F's wait, and
    if (--h->pcThinkDelay == 0) {
      if (h->dispOpenPend) battleDispatchOpen(h);                               //   C1/40A6 on C1/40A0's
      else { h->schedDispatchDelay = 0; battleDispatchScheduled(h); }           //   (the demo's: battleCommitDemoTech)
      // C1/B967 ran no action (C1/B9B8's cancel, a dropped target, a fallen actor): C1/85D1 -> the handler's tail now.
      if (h->h12TailPc && !h->actActive) { h->h12TailPc = 0; battleH12Tail(h, LL_CONT_DISPATCH, -1); }
    }
  }
  for (int slot = 0; slot < 8; slot++) {
    // A turn with no action whose handler posted a message (0B 0C 0D 0F 11 14 ..., battle_ai_interp.md sec. 23): CD/0295's
    // waits run inside the handler, then C1/8E4A's step, C1/8E78, and the ATB handler's tail C1/84D9 (the reload) ->
    // C1/860A (C1/883D, C1/B223) -> C1/881C -- all on the frame the box's last wait returns.
    if (h->enMsgHold[slot] > 0) {
      if (h->nameBoxT >= 0) battleNameBoxFrame(h);
      if (--h->enMsgHold[slot] == 0) {
        int atk = slot + 3;
        if (h->enGoneHold[slot]) {                                  // C1/8DA4-8DCF after the name box (see the tgt-gone arm)
          uint8_t* sg = h->mem; h->enGoneHold[slot] = 0;
          battleAiActionHeader(sg);                                 // C1/8DA4 JSR C1/ACF2
          sg[BR_TARGET_LIST] = sg[BR_RESOLVED_TARGETS];                                  // C1/8DA8-8DAB
          BT_MVREQ(h, slot) = 0x04;                                    // C1/8DC5-8DC7
          sg[BR_AI_REEVAL_MARK + slot] = 0xFF;                                 // C1/8DCA-8DCC
        }
        battleAtbLoad(h->mem, atk); battleAtbRearm(h->mem, atk);    // C1/84D9 (the reload after the turn)
        if (h->stSweepAtEnd == atk + 1) {                           // the scan's C1/860A, held with the turn
          h->stSweepAtEnd = 0;
          battleDisabledSweep883D(h);
          battleH12Tail(h, LL_CONT_H12, slot);                      // C1/B223, then the step and C1/881C
        } else battleSpanEndArm(h, slot);                           // the step (aiTurnAdv) and C1/881C
        // ...and the handler returns into the loop: C1/8120's head on this frame, the idle tick's frame A next and its
        // first ATB pass on frame B -- as after an action's end.
        h->iterPh = 0; h->mem[BR_GROUP_UPLOAD_REQ] = 0; h->msgHoldEndF = h->frames;
        if (!h->mem[BR_ACTION_ACTIVE] && !battleThinkPending(h)) battleIterHead(h);
        battleTrace(h, "enemy-message-end");
      }
      continue;
    }
    if (h->enThinkDelay[slot] <= 0) continue;
    if (h->actActive || h->ctrPendSlot >= 0) continue;            // a window animates (or a decoded counter waits on its
                                                                  //   open: the ROM is inside it) -> hold the think
    if (h->nameBoxT >= 0) battleNameBoxFrame(h);                  // CD/0295's waits (the box posted at the turn)
    if (h->enThinkDelay[slot] == CT_BATTLE_ENEMY_THINK) h->mem[BR_GROUP_UPLOAD_REQ] = 0;   // C1/4062 STZ $E5, after C1/405F's wait
    if (--h->enThinkDelay[slot] == CT_BATTLE_ENEMY_THINK) {                  // CD/02C7 returned: C1/8DA4's C1/ACF2,
      if (h->mvPendHdr && h->mvPendAtk == slot + 3) h->mvPendDecoded = 1;    //   the effect, then C1/4058, now -- or, for
      else { battleAiActionHeader(h->mem); battleArriveDecode(h, slot + 3); }   //   a C1/AC57-at-once turn, C1/4058 alone
      battleOpenWipe(h); }
    if (h->enThinkDelay[slot] > 0) continue;                      // still thinking (CT_BATTLE_ENEMY_THINK frames)
    battleArrive(h, slot + 3);                                    // think done -> open the deferred window (C1/40A6)
  }
}
// The turn's close after its action returned (C1/AC57's RTS): the reloads, the record clears, C1/85D1 and the
// handler's tail. Returns 1 when the tail waits on a lifeline revive (the caller's FD/ACEE then waits too).
int battleTurnTail(CtBattleHost* h, int atk, int isPc, int wasCounter, int statusFx) {
  uint8_t* s = h->mem;
    // FD/AB30's forced physical returns into C1/852F, not into C1/85D1: `STA $B3F4`, C1/B575 -- the seat still cannot
    // choose, so FD/A8FE zeroes its record, starts its ATB over and gives the command window to the next one waiting
    // (C1/B961 -> C1/1BAA) -- and only then C1/BCE1. A seat the action itself cured keeps its record and its window.
    if (h->actForced && isPc && !statusFx) { s[BR_CMD_OWNER_SEAT] = (uint8_t)atk; battleDisabledSweepB575(h); }
    if (!statusFx) {                                            //   the turn's reload / latch / settle below (C1/895B)
    // ...but not a counter's: C1/BCE1 reloads `$B18B`'s timer at a turn's close, and a when-hit counter leaves the
    // provoking turn's C1/8706 loop through C1/882F (`$B18B := 00`) without reaching it.
    // ...nor the run-off's: its script ends the window and the flee's end goes through C1/8212's chain, so seat 0's
    // `$99DD` / `$9F22` stay as they are. battle_atb_reload.md.
    if (!wasCounter && !h->actEndByScript) {   // (NO RELOAD FOR THE RUN-OFF)
    battleAtbLoad(s, atk);                                      // reload the countdown (C1/BCE5-BCEB, C1/BD6F: a PC's $9F22 too)
    battleAtbRearm(s, atk);                                     //   ...and re-arm its flag (C1/BCEE-BCF5)
    }
    // C1/BDB3 -- a PC tech reloads every participant ($B2EA, $B2EB, $B2EC; FF ends the list): `$AFAB = $B158` +
    // C1/BD6F, then `$AFAB += $AFAB * f / 10` (cap FF; f = CC/2BDC[id] & 0F for k = 1, CC/2BEB[id] & 0F for k = 2),
    // mirrored to $9F22. Participant 0's factor never applies (C1/BE17 divides by the $2A C1/C90B left, 0).
    // battle_dual_triple_techs.md sec. 8.
    if (isPc && h->actDropTech) {                              // C1/C72B `$AF23 = 1` -> C1/BB8B -> C1/BC5A: C1/BDB3 for the
      int fl = s[BR_ATB_FLAG + atk];                                 //   tech whose pass was empty (`$B188 = 0`, the flag's record
      s[BR_ACTION_NO_TARGET] = 1; s[BR_CMD_PENDING + atk] = 0;                       //   arm), then C1/BCF8 (`STZ $AF22`, C1/BD6B)
      if (fl) s[BR_CMD_RECORD + atk * 7] = 0;
      battleTechCoReloadBDB3(h, h->actDropTech);
      s[BR_PC_ACTION_OPEN] = 0;
    } else if (isPc && h->actTechId > 0) battleTechCoReloadBDB3(h, h->actTechId);
    // ($B3F4 and the arm C1/85B1-85BE took are the seat that confirmed: a dual's $AE91 is its participant 0.)
    if (isPc && !wasCounter) battleCloseRecordsBCF8(h, s[BR_CMD_OWNER_SEAT]);   // C1/BCE1 / C1/BC5A, both into C1/BCF8
    }
    if (isPc && !statusFx && !h->actForced) battleTurnReturn85D1(h, s[BR_CMD_OWNER_SEAT]);   // the command has run: C1/B967 returns into C1/85D1
    // The acting PC already left the queue at dispatch (battleOpenAction): no dequeue here.
    // The enemy's turn returns into C1/84D9 and C1/84E9 `JMP C1/860A`: the disabled-seat sweep C1/883D, then
    // C1/860D-8626 -- the $B186 bit and the dead-flag sweep C1/B223, which revives a fallen PC with a lifeline
    // (battleH12Tail) before the eval C1/881C. The action's own FD/ACEE comes first (C1/8E88 in C1/8E78's tail,
    // FD/AB30's after its C1/AC57). A PC's committed command (C1/85CE `JSR C1/B967`) returns into C1/85D1 -> C1/860D
    // the same way, past C1/883D (h12TailPc).
    int tailWaits = 0, tailRan = 0;
    int turnSlot = (!isPc && atk >= 3 && atk < 11) ? atk - 3 : -1;
    if (h->stSweepAtEnd && h->stSweepAtEnd == atk + 1 && !statusFx) {
      h->stSweepAtEnd = 0;
      battleShowRecordsClear(s);                                // C1/8E88 JSL FD/ACEE
      battleDisabledSweep883D(h);
      tailWaits = battleH12Tail(h, LL_CONT_H12, turnSlot); tailRan = 1;   // (C1/881C waits with a revive)
    } else if (h->h12TailPc && isPc && !statusFx && !h->actForced && !h->actEndByScript) {
      h->h12TailPc = 0;
      battleShowRecordsClear(s);                                // the command's FD/ACEE (C1/BC56 / C1/C01D)
      tailWaits = battleH12Tail(h, LL_CONT_H12, -1); tailRan = 1;
    }
    // A counter's close: C1/8780 `JSR C1/8CF9` returns into C1/8787 `JSR C1/B223` -- the sweep, which takes a fallen enemy
    // that countered off the roster again -- then the loop's tail and its step-less C1/881C (battleSpanEndArm). A lifeline revive the sweep
    // meets waits there as on the handler's own tail, and the eval after it (battleLifelineResume -> battleH12TailRest).
    if (!tailRan && turnSlot >= 0) {
      int ctrMore = 0;                                          // another victim's counter still in the loop (C1/87FE ->
      if (wasCounter)                                           //   C1/8694): C1/881C's eval waits for the loop's end
        for (int k2 = 0; k2 < 8; k2++) if (h->enCounterDelay[k2] > 0) ctrMore = 1;
      if (wasCounter && battleDeadFlagSweep(h, 0, LL_CONT_H12)) { h->llSlot = turnSlot; h->ctrLoopDue = 2; tailWaits = 1; }
      else if (wasCounter && (battleLoopSweep8809(h), ctrMore)) {   // C1/8809, after C1/8787
        // One counter's end goes straight to the next victim's (C1/8E7D -> C1/87FE -> C1/8694) with no C1/8C09 eval
        // between, so only the step runs here.
        if (h->aiTurnAdv[turnSlot]) { h->aiTurnAdv[turnSlot] = 0; battleAiAdvance(h, turnSlot); }
      }
      else battleSpanEndArm(h, turnSlot);
    }
    return tailWaits;
}
// The action's own script, one frame of it: loaded once, on the first pass the staging pre-roll has ended (C1/4623 loads
// it before the waits C1/4841-48EB, and C1/40B0 runs it after them: nothing in between can skip it), then ticked.
// `isTech` / `pcSide` are battleAscArm's. battle_action_clock_stall.md.
static void battleActScriptFrame(CtBattleHost* h, int rel, int isTech, int pcSide) {
  if (rel < battleActPreroll(h)) return;
  if (!h->actScriptEnd) {
    battleAscArm(h, h->mem[BR_ANIM_SELECTOR], isTech, pcSide);
    h->actScriptEnd = 1; h->actEndHold = 0; h->actSpan = 0x7FFF;
  }
  battleAscTick(h, rel);
}
// A frame the main thread spends inside a `JSL C7/0004` (sndStall) is not a frame of the action: its waits are C1/007E's,
// made one after the other by that same thread (C1/4841-4867, C1/40B0-40CE, C1/40E1-41BA), so the stall puts off what is
// left and drops none of it. The action's clock (rel = frames - actStart) stands with it.
void battleActClockHold(CtBattleHost* h) {
  if (!h->actActive) return;
  if (h->fxStageAct == h->actStart) h->fxStageAct++;               // (the staging's key follows its action)
  h->actStart++;
}
// A frame older: the numbers on screen, the struck enemy's flash and pose, the death sounds waiting.
static void battleActAge(CtBattleHost* h) {
  uint8_t* s = h->mem;
  battleDeathSfxTick(h);                                         // CD/0043's $CCEA wait, then the #95 post
  h->deathCceaSeen = h->mem[BR_FX_PROGRAM_ENDED];                             // what next frame's wait loop reads (CD/3E75 first)
  for (int i = 0; i < CT_BATTLE_FX_POOL; i++)                    // age every live popup (per render frame), and step its
    if (h->popups[i].active) {                                   //   row along the curve its `$A0DC` picks (battlePopupRise)
      if (++h->popups[i].age >= battlePopupLife()) h->popups[i].active = 0;
      else battlePopupRise(h, &h->popups[i], i);
    }
  if (s[BR_ACTION_ACTIVE]) battlePopupAnimator(h);                         // CF/E74B `LDA $A013 / BEQ` .. CF/E759 `JSR CF/E781`
  if (h->flashLeft > 0 && --h->flashLeft == 0) { h->flashTarget = -1; h->fxFlashPal = -1; }
  if (h->hurtPoseLeft > 0 && --h->hurtPoseLeft == 0) h->hurtPoseTgt = -1;   // struck-enemy hurt pose (~15f)
}
// A frame with no action live: nothing of a tech's picture stays, and the interpreter is disarmed.
static void battleActIdle(CtBattleHost* h) {
  h->fxAtkPal = -1; h->fxAtkPose = -1; h->fxEnemyRearup = 0; h->critAnim = 0;
  // CT_BATTLE_ASCTRACE names the frame the interpreter is disarmed: clearing ascOn is what
  // stops battleStanceRender drawing the pose engine's published index (h->ascPmPose).
  if (h->ascOn && getenv("CT_BATTLE_ASCTRACE"))
    fprintf(stderr, "asc off f%d (no action live)\n", h->frames);
  h->ascOn = 0;
  // $993C is left as the script left it: the ROM restores it only through C1/5E8B (op 6A,
  // op 6C's off arm), for the track's combatant or the $A018 list -- never all eleven, so an
  // empty slot keeps the boot's 00 beside its $9888 FF (disasm/notes/battle_objpal_restore.md).
  if (h->ascOwnsFlash) { h->flashTarget = -1; h->fxFlashPal = -1; h->ascOwnsFlash = 0; }
  h->fxScriptFlashMask = 0;
}
// The effect load, C1/4833-48EB, one frame each (battleFxActionLoadFrame): the caster's sheets, C1/4857 `JSL CD0018`
// = CD/0F2C when `$987C` != FF (D1:6240[fx*4] and the two background programs, CD/0D53 -> CD/15D5), the frame table.
// Its rel 0 is the $A013 rise's frame; a frame not yet run runs on the next pass, before that pass's own.
// battle_fx_program_census.md.
static void battleActLoadFrames(CtBattleHost* h, int rel) {
  if (!h->actEndByScript && rel >= 0 && rel <= battleActPreroll(h)) {
    if (h->fxStageAct != h->actStart) { h->fxStageAct = h->actStart; h->fxStageNext = 0; }
    while (h->fxStageNext <= rel) battleFxActionLoadFrame(h, h->fxStageNext++);
  }
  // ...and, before those eight packets, the load's palette: CD/0F04 / CD/0F20 `JSR CD/0E79` arms the fade of CGRAM $10-$1F
  // down to black (CE:EFFE, mode 50), then CD/3E3B waits it out (31 or 15 frames) -- in the ROM's order the arm, the
  // wait, CD/0F33, CD/0F3F, the four sheets and the map's two, and the load's last frame above. CD/0453's fade back up
  // (CE:F006) later starts from that black.
  { int w = battleActLoadWait(h);
    if (!h->actEndByScript && w && rel == battleActPreroll(h) - CT_FX_LOAD_TO_FIRST_OP - 8 - w)
      battleFxLoadPalArm(h->mem); }
}
// The action's close is its script's. C1/40CE `LDA $9876 / BEQ ->40B0` is the action loop's only exit for every
// action -- enemy, PC tech, item, run-off -- and every script ends in op 01 (C1/4CF7 -> C1/4D00 INC $9876); there is
// no per-action length in the ROM. The pinned spans (CT_SPAN_ENEMY_AVG, battlePcTechSpan, battlePcItemSpan) remain
// only as the fallback when there is no ROM or no script.
static void battleActScripts(CtBattleHost* h, int rel, int isPc) {
  if (!isPc && h->animParsed) {
    battleActScriptFrame(h, rel, h->actIsTech, 0);
  }
  // ---- The PC tech's own script. PC scripts resolve through CD/5EF0[$9877*2] (techs) into bank CE (C1/4617 then
  // C1/4623 `LDA $CE0000,X`), not the CD tables the enemy arm reads. The script owns the caster's and its co-actors'
  // feet, facings and poses (battleAscSetPos).
  if (isPc && h->actIsTech) {
    battleActScriptFrame(h, rel, 1, 1);
  }
  // ---- The PC physical's (battlePcAtkArm): CD/5EC6[$9877] into bank CE, armed where the pre-roll ends, closed by
  // its op 01 as a tech's is.
  if (isPc && h->actPhysScript) {
    battleActScriptFrame(h, rel, 0, 1);
  }
  // ---- The PC item's own script, a bank-CE multi-track script like a tech's: C1/475B takes the item id ($AE93),
  // makes `sub = id - 0xBC`, reads the 7-byte config CD/5C26[sub*7] (+0 -> $9877, battleActionSpan), and C1/47C6
  // `LDA $CD63F0,X / STA $9878` + C1/47D7 `LDA $CE0000,X` load the script header. Its sounds are its own op-0x78/
  // 0x79/0x7A; op 0x7A's pan is the resolved target's X ($A2B0), not the caster's. Closed by its op 01.
  if (isPc && h->actItemId > 0) {
    battleActScriptFrame(h, rel, 2, 1);
  }
  if (h->actScriptEnd && h->ascStall && h->actSpan == 0x7FFF) {     // an underived opcode stopped the script (a tech's
    h->actSpan = rel + 2;                                            //   or an enemy's): it can never reach its 01 --
    if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "asc f%d rel=%d STALLED script -> closing the action without its op 01\n", h->frames, rel);
  }                                                                  //   close now (traced above)
}
// ---- An action that ends when its script does (battle_flee.md 5.2): the action loop C1/40B0-40CE falls through to
// C1/40D3's #FF post, then up to five frame waits to `STZ $A013` (C1/41BA): C1/40E1 (the `$5D9B` re-test), C1/4116
// (before the CC/F06B wipe and the C1/411D scan-all), C1/414B, C1/41B4, C1/41B7. This one's span is written on its
// end-action frame.
static void battleActCloseTail(CtBattleHost* h, int rel) {
  uint8_t* s = h->mem;
  if ((h->actEndByScript || h->actScriptEnd) && h->actEndRel > 0) {
    if (rel == h->actEndRel) {
      if (battleSfxPostScriptNoPan(h, 0x18, 0xFF /* C1/40D3 */) || !gBattleSndOn)
        if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d act-end id=FF (C1/40D3, no pan; the script's own end)\n", h->frames);
      // The tail: C1/40E1 `JSR C1/007E` then `LDA $5D9B / BNE ->40E1` (one frame, more while the programs run),
      // C1/4116 `JSR C1/007E` + CC/F06B + the C1/305C loop (no wait in it), then C1/4138 walks the target list $AC5C:
      // an entry 0/1/2 (a PC victim) takes C1/4148 -- C1/414B, C1/41B4, C1/41B7 = three more waits; the FF terminator
      // first takes C1/41BA `STZ $A013` at once. So 5 frames with a PC victim, 2 without.
      int pcIn = battleClosePcVictim(h);                           // (the run-off's own list: C1/895B)
      h->actSpan = h->actEndRel + 2 + (pcIn ? 3 : 0);
    }
    { int e2 = h->actEndRel + 1 + h->actEndHold;                    // C1/40E1's re-test frame
      if (rel == e2 && s[BR_FX_PROGRAM_RUNNING]) { h->actEndHold++; h->actSpan++; }   //   `LDA $5D9B / BNE ->40E1`: one more frame
      // ...and once it passes, C1/40EF `STZ $AB4E` and C1/40F2-40F9 `LDX #0027 / STZ $A1A8,X / DEX / BPL`: the effect
      // objects' modes and timers go a frame BEFORE CC/F06B's wipe (C1/4116's wait is between) -- an object whose
      // animation still had a cell is not drawn on that last frame. battle_fx_sprites.md (Frog's 24: C1:40F8 at f1179,
      // CC:F07A at f1180).
      else if (rel == e2) { s[BR_PAL_ROTATE_ON] = 0; memset(s + BR_FX_OBJ_ANIM_MODE, 0, 0x28); }
      else if (rel == e2 + 1) { battleCloseRebase40FB(h);         // C1/40FB-4114, then
                                CtBattlePcLadderWipe(h);          // C1/4119 JSL CC/F06B: the roles to FF, $5D80.. zeroed
                                // ...and C1/411D-4131, the status loop, on the same frame -- before C1/4138's walk of
                                // the victims, whose PC entries wait three frames more (C1/414B, 41B4, 41B7).
                                // battle_status_render.md.
                                battleStatusCloseService(h);
                                h->actCloseWiped = 1;                //   (once: the act-end below does not repeat it)
                                h->menuPassHold = 1;                 //   (C1/4116 on: no C1/10FA menu pass to the close)
                                // ...then C1/4138's walk: with a PC among the victims, C1/4148 `JSR C1/41BE` -- the seats
                                // the shown damage will fell (`$A119,k`) -- before C1/414B's wait.
                                if (battleClosePcVictim(h)) battleCloseDoomed41BE(s); }
      // C1/414E-41AC, after that wait: each flagged seat's fallen pose D1:5F42[char * 4 + facing] through C1/1C4A, the
      // flag cleared, `LDA #02 / STA $A118` (the NMI's countdown to the seats' tile upload, CF/E510), then the waits
      // C1/41B4 / C1/41B7 to `STZ $A013` -- a PC the action kills is down two rows before its HP is written.
      // battle_pc_pose_ladder.md.
      else if (rel == e2 + 2 && h->actCloseWiped && battleClosePcVictim(h)) {   // (C1/4138: a PC in the list, felled or not)
        for (int k = 0; k < 3; k++)
          if (s[BR_PC_DOOMED + k]) { s[BR_PC_DOOMED + k] = 0; CtBattlePcLadderFallen(h, k); }   // (THE DOOMED SEAT'S POSE)
        s[BR_SEAT_TILES_UPLOAD_COUNT] = 2;                                             // C1/41AF
      } }
  }
}
// Project $993C onto the render fields (flashTarget / fxFlashPal). $993C is the OAM attribute's palette field (bits
// 1-3), so the stance-palette number is $9888 >> 1 (PC seats 5, 6, 7; each enemy its staged palette). The picture's
// $993C is the uploaded one (h->objPalShown) and every combatant carrying 08 is white; the single flashTarget below
// is the older single-victim view. battle_hurt_flash_sync.md.
static void battleActFlashProject(CtBattleHost* h, int ascDrives) {
  h->ascOwnsFlash = ascDrives;
  h->fxScriptFlashMask = 0;
  if (ascDrives) {
    int lit = -1;
    for (int c = 0; c < 11; c++) if (h->objPalShown[c] == 0x08) { if (lit < 0) lit = c; h->fxScriptFlashMask |= 1 << c; }
    { static int lastMask = -1;                                   // CT_BATTLE_ASCTRACE: the picture's white set
      if (h->fxScriptFlashMask != lastMask && getenv("CT_BATTLE_ASCTRACE"))
        fprintf(stderr, "scriptflash f%d mask=%03X\n", h->frames, h->fxScriptFlashMask);
      lastMask = h->fxScriptFlashMask; }
    // flashLeft stays 1 while lit: battleActAge's countdown then clears the pair every
    // frame and this projection immediately re-sets it, so `flashLeft > 0` keeps meaning "flashing" for
    // the trace line and for anything else that reads the legacy triple.
    if (lit >= 0) { h->flashTarget = lit; h->fxFlashPal = BT_OBJPALDEF(h, lit) >> 1; h->flashLeft = 1; }
    else if (h->flashTarget >= 0)          { h->flashTarget = -1; h->fxFlashPal = -1; h->flashLeft = 0; }
  }
}
// ---- The unscripted PC physical's weapon sounds (the fallback route; battle_sfx_ops_inputs.md sec. 4-7): the
// script's first sound op 7C (C1/61EB: cmd $18, id `CD/6D4C[$A4E7]`, pan `$1D0C,$A014`) is placed on `rel` --
// arrival + 2 for a melee, dispatch + 24 for the no-walk route (measured offsets, not derived from a ROM counter:
// sec. 7.6). The crit's script CE/03CC (`$9877 == 0x01`) carries a second op 7D (C1/61F5, `CD/6DAC[$A4E7]`), posted
// 41 frames after the first, same pan. `h->actItemId == 0`: an item's sounds come from its own script.
static void battleActWeaponSound(CtBattleHost* h, int rel, int isPc) {
  uint8_t* s = h->mem;
  if (isPc && !h->actIsTech && h->actItemId == 0 && !h->actPhysScript && !h->actMiss && h->sfxAtkPosted < 2) {
    long rl = 0; const uint8_t* srom = CtBattleRom(&rl);
    int slot = h->actAttacker;                                    // $AE91, the acting battle slot
    unsigned wpn = s[BR_PC_WEAPON + (unsigned)slot * 5];                 // $1C48[5*$AE91] -> $A4E7 (C1/4341-4349)
    // pan = `LDA $A014,Y / TAX / LDA $1D0C,X` = the caster's screen X (C1/61EB/61F5). The port's live
    // per-combatant X (BT_LIVEX) is that byte.
    uint8_t pan = h->mvInited ? (uint8_t)BT_LIVEX(h, slot) : s[BR_FOOT_X + slot];
    int twoSlash = (h->actCrit && s[BR_ANIM_SELECTOR] == 0x01);              // CE/03CC = the script carrying the 7D
    if (h->sfxAtkPosted == 0) {
      int sfxRel = h->pcAtkAnchored ? (h->pcAtkArrRel >= 0 ? h->pcAtkArrRel + CT_PC_SFX_AFTER_ARRIVAL : -1)
                                    : CT_PC_SFX_NO_WALK;
      if (sfxRel >= 0 && rel >= sfxRel) {
        if (srom && ROM_SFX_TBL_7C + wpn < (unsigned long)rl) {
          uint8_t id = CtRomByte(srom, 0x400000L, (long)(ROM_SFX_TBL_7C + wpn));                 // CD/6D4C[$A4E7]  (C1/61EB)
          battleSfxPost(h, 0x18, id, pan);                         // cmd $18 (C1/61EB `LDA #18`)
          h->sfxAtkRel = rel;
          if (getenv("CT_BATTLE_TRACE"))
            fprintf(stderr, "battlesfx f%d rel=%d op7C slot=%d wpn=%02X id=%02X pan=%02X\n",
                    h->frames, rel, slot, wpn, id, pan);
          h->sfxAtkPosted = twoSlash ? 1 : 2;                      // 1 = the 7D is still due
        } else h->sfxAtkPosted = 2;                                // no ROM -> never retry (no guessed id)
      }
    } else if (rel >= h->sfxAtkRel + CT_PC_SFX_CRIT_2ND) {         // the 7D, anchored on the 7C
      if (srom && ROM_SFX_TBL_7D + wpn < (unsigned long)rl) {
        uint8_t id = CtRomByte(srom, 0x400000L, (long)(ROM_SFX_TBL_7D + wpn));                   // CD/6DAC[$A4E7]  (C1/61F5)
        battleSfxPost(h, 0x18, id, pan);                           // cmd $18 (C1/61F5 `LDA #18`)
        if (getenv("CT_BATTLE_TRACE"))
          fprintf(stderr, "battlesfx f%d rel=%d op7D slot=%d wpn=%02X id=%02X pan=%02X\n",
                  h->frames, rel, slot, wpn, id, pan);
      }
      h->sfxAtkPosted = 2;
    }
  }
}
// The visual strike (the animation's strike moment, not the HP apply): hurt flash and knockback.
static void battleActStrike(CtBattleHost* h, int isPc, int ascDrives) {
  h->actApplied = 1;
  // The fallback route's strike, on the pinned CT_CRONO_STRIKE / CT_GATO_STRIKE frame: fired by a 1E super (C1/56CC)
  // or a physical's 50 ShowDamage (battle_span_emergence.md sec. 3; a tech's 50 is its late damage), and always
  // without a parsed script. None for an item (battle_item_slice.md sec. 5) or a miss (battle_miss_evade.md sec. 2);
  // the popup spawns late, below (battle_hp_timing.md sec. c).
  int wantStrike  = (!h->animParsed || h->animHasStrike || (h->animHasShowDmg && !h->actIsTech)) && h->actItemId == 0
                    && !h->actMiss;
  if (wantStrike) {
    // While the interpreter drives, the flash is the script's own op 0x69/0x6A. What script event marks the
    // knockback/hurt pose below is underived (battle_hurt_flash_sync.md A9.1), so they stay on strikeRel.
    if (!ascDrives) { h->flashTarget = h->actTarget; h->flashLeft = CT_FX_FLASH_DUR; h->fxFlashPal = battleFlashPal(h->actTarget); }
    if (h->actTarget >= 0 && h->actAttacker >= 0) {           //   inside the span, before the HP write lands.
      // The victim's live recoil is the victim track's own `A9 dd` (e.g. GATO's `76 00 03 | 0C | A9 04`), run by the
      // interpreter's move-forward mover (battle_enemy_move_target.md, "the move-forward mover").
      h->fxKnockTarget = h->actTarget;
      // An enemy victim's foot does not move during a hit; its recoil is its hurt pose (E3 0x0C, held ~15f;
      // battle_anim_polish2.md item 1). Not while the interpreter drives: the hurt pose is then the victim track's
      // own playAnim, published when the script reaches it.
      if (h->actTarget >= 3 && !ascDrives) {                     // (a PC victim gets no offset at all: see
        h->hurtPoseLeft = CT_ENEMY_HURT_POSE_F; h->hurtPoseTgt = h->actTarget;   //  CT_FX_KNOCK_MAG)
      }
    }
  }
  battleTrace(h, "strike");
}
// Fallback only (no parsed script): GATO's attack-B flurry ($9877 = 0x34) pulses the struck PC's flash on each fist
// onset (battle_polish3.md sec. 1). With the interpreter, CD/7B8F's own seven `78 46 / 69 00 / 06 05 / 20 03 / 6A /
// 06 03 / 20 04` blocks do it.
static void battleActFlurryFlash(CtBattleHost* h, int rel, int isPc, int ascDrives) {
  uint8_t* s = h->mem;
  if (!ascDrives && !isPc && s[BR_ANIM_SELECTOR] == 0x34 && h->actTarget >= 0 && h->actTarget < 3 && !h->actMiss) {  // no flurry flash on a MISS
    int per = CT_FLURRY_FLASH_DWELL * 2;                                    // fist+retract period (16f)
    int flurryEnd = CT_FLURRY_FLASH_WINDUP + per * CT_FLURRY_FLASH_CYCLES;  // window [WINDUP, WINDUP+96)
    if (rel >= CT_FLURRY_FLASH_WINDUP && rel < flurryEnd &&
        ((rel - CT_FLURRY_FLASH_WINDUP) % per) == 0) {                      // a fist onset
      h->flashTarget = h->actTarget;
      h->fxFlashPal  = battleFlashPal(h->actTarget);
      h->flashLeft   = CT_FLURRY_FLASH_DUR;                                 // ~7f on -> 9f off completes the 16f period
    }
  }
}
// The span's end of an action that hit: its effect's slots written, the deaths, the charm roll, the count.
static void battleActApplyHit(CtBattleHost* h, int atk, int isPc, int wasCounter) {
  uint8_t* s = h->mem;
  // C1/AC57 `JSR C1/BFA4 / JSR C1/AC85` -> C1/EC7F: every action's span end writes what its effect staged in the slots
  // $B328 (C1/EBF8 -- the damage, a heal's negated restore, an MP lane, a drain's two sides, a miss's flag-20 zero),
  // all three sets, then clears them (ED84 FD/ACFD). EC7F is called only from C1/8B0C and C1/AC85, and AC85 is every
  // action's. The when-hit counter is armed first, per victim.
  battleApplySlotsEC7F(h);
  if (!h->actStatusFx && !h->actEndByScript && !wasCounter && !h->actDropTech) battleEarlyDeathB762(h);   // C1/863D
  if (h->actItemId > 0)
    for (int vi = 0; vi < h->actTgtN && vi < 8; vi++) battleItemFxTrace(h, h->actTgtList[vi], h->actItemId);
  // The charm roll (C1/E9D5 at the physical hit tail 1D34C; battle_drop_charm.md): a PC physical hit rolls to steal
  // the target's charm item iff the attacker's staged header byte +7 bit 1 ($AE4D) is set (Ayla's Charm only).
  // The header staging is ported (battle_formula.c battleStageAtkHeader, C1/D5EF -> C1/EB0E fills $AE4D), and a tech's
  // D2DE runs the roll (battleTechCharmE9D5). The physical path's own `D345 LDA $AE4D / AND #02` arm is never taken:
  // no header a physical stages sets bit 1 (tools/charm_arm_census.py), so here the roll is drawn only when
  // CT_BATTLE_CHARMTEST=<chance> forces it (a test of battleCharmRoll, not a game path).
  if (isPc && !h->actIsTech && h->actItemId == 0 && h->actTgtN >= 1) {
    const char* cf = getenv("CT_BATTLE_CHARMTEST");
    if (cf) battleCharmRoll(h, atk, h->actTgtList[0], atoi(cf));   // forced only
  }
  // The status rider (C1/D338-D342) runs at dispatch, inside battleComputeDamage right after C1/DCAD; the span
  // end only writes the HP (C1/ED1A).
  if (isPc) h->pcAttacks++; else h->enemyAttacks++;
  // The multi-victim trace (battle_multitarget.md sec. 0/4): per-victim damage, resulting HP and the alive list
  // ($AF02). Only for actTgtN > 1 under CT_BATTLE_TRACE, so single-target output is unchanged.
  if (h->actTgtN > 1 && getenv("CT_BATTLE_TRACE")) {
    printf("battle-multi f%d atk=%d group=%02X n=%d", h->frames, atk, battleTechGroup(h->actTechId), h->actTgtN);
    for (int vi = 0; vi < h->actTgtN; vi++) { int vb = battleBlock(h->actTgtList[vi]);
      printf(" [cmb%d dmg%d hp%d]", h->actTgtList[vi], h->actTgtVal[vi], s[vb + 3] | (s[vb + 4] << 8)); }
    printf(" af02=%02X%02X%02X%02X\n", s[BR_ENEMY_ALIVE_ID], s[BR_ENEMY_ALIVE_ID + 1], s[BR_ENEMY_ALIVE_ID + 2], s[BR_ENEMY_ALIVE_ID + 3]);
  }
}
// ...and of one that missed, or of the run-off: no HP write, no landed attack counted.
static void battleActApplyMiss(CtBattleHost* h, int atk, int isPc) {
  uint8_t* s = h->mem;
  if (!h->actEndByScript) battleApplySlotsEC7F(h);           // C1/AC85: the miss's slot (flag 20) zeroed, the slots cleared
  if (isPc) h->pcMisses++;
  // One-shot trace of the miss presentation (battle_miss_evade.md sec. 3): the target HP flat, the "MISS" popup
  // (kind 1) live, no hurt flash or hurt pose. Read by the forced-miss regression check.
  if (!h->missReported) {
    h->missReported = 1;
    int tb2 = battleBlock(h->actTarget), thp = s[tb2 + 3] | (s[tb2 + 4] << 8);
    printf("battlemiss: f%d pc=%d tgt=%d tgtHP=%d(dmg0,flat) missPopup=%d hurtPose=%d flash=%d span=%d\n",
           h->frames, atk, h->actTarget, thp, h->missPopupSpawned, (h->hurtPoseLeft > 0), (h->flashLeft > 0), h->actSpan);
  }
}
// The span's end (`$A013` 0 <- 1, C1/41BA's STZ): the HP apply, the death and the dissolve land on this last frame, and
// the action is over.
static void battleActSpanEnd(CtBattleHost* h, int isPc) {
  uint8_t* s = h->mem;
  int atk = h->actAttacker;
  // A miss applies no HP (C1/EC39 zeros the 0x20-flagged stage before the EC99 HP write) and is no landed attack
  // (battle_miss_evade.md sec. 3), but the turn is consumed. A script-ended window (the run-off) applies nothing:
  // the flee's end writes back through C1/8212's chain.
  // The counter path's arm (C1/8626-8704), for every action that reaches its tail, hit or miss (C1/BB2D: nothing
  // reads the result); not a status timer's action 7F nor a script-ended window.
  // (A command whose message is due arms it after the message: C1/8626 is past C1/BC21 -- battleCmdMsgTick.)
  int cmdMsg = battleCmdMsgDue(h, isPc);
  if (cmdMsg) { h->cmdMsgTgtN = h->actTgtN; memcpy(h->cmdMsgTgt, h->actTgtList, sizeof h->cmdMsgTgt); }
  else if (!h->actStatusFx && !h->actEndByScript && !h->actCounter && !h->actDropTech)   // (C1/BC5A: no C1/BC4A, no victims)
    battleCounterArmROM(h, h->actTgtN, h->actTgtList);
  int wasCounter = h->actCounter;                          // (kept for the reload below)
  h->actCounter = 0;                                       // (a counter runs inside C1/8706's loop: it arms none)
  if (h->actStatusFx) {
    // a status timer's action 7F applies its staged slots after the close (battleStatusActClose, C1/AC85 -> C1/EC7F)
  } else if (!h->actMiss && !h->actEndByScript) battleActApplyHit(h, atk, isPc, wasCounter);
  else battleActApplyMiss(h, atk, isPc);
  int statusFx = h->actStatusFx;                              // a timer handler's action 7F takes no turn: none of
  // A PC tech's command reads the charm's marker first (C1/BC21): its message holds the close (battleCmdMsgTick).
  int tailWaits = cmdMsg ? (battleCmdMsgBC21(h, atk), 1) : battleTurnTail(h, atk, isPc, wasCounter, statusFx);
  // No re-aim here: a PC's facing after its action is whatever its script left (a plain attack's own op 72, C1/5FDE ->
  // C1/75CC), until the idle walk's re-aim latch C1/2F22 turns him and publishes the pose.
  s[BR_ACTION_ACTIVE] = 0;                                              // clear the action freeze: the tick gate + ATB unfreeze
                                                              //   ($95DB, the command sub-mode, is not touched)
  // FD/ACEE on the closing frame -- the caller's, after C1/AC57 returns: not for the revive's action 7A, whose caller
  // (the sweep) runs it after the message (C1/B38A).
  if (!tailWaits && !(statusFx && h->stActHandler == BATTLE_LL_HANDLER)) battleShowRecordsClear(s);
  h->actActive = 0; h->actAttacker = -1; h->actTarget = -1; h->fxAtkPal = -1; h->fxAtkPose = -1;
  h->actTgtN = 1; h->actTgtList[0] = -1; h->actTgtVal[0] = 0;  // battle_multitarget.md: consume the per-action victim list (no stale leak)
  h->fxEnemyRearup = 0; h->fxKnockTarget = -1;                    // the struck marker ended at animRel (above)
  battleTrace(h, "act-end");                                 // span end: HP applies and timers reload here
  // C1/4119 JSL CC/F06B, the close's wipe -- once per action: a script-ended tail ran it at C1/4116 already (above);
  // a second one would restart `$9931` (CC/F0E6) late.
  if (!h->actCloseWiped) { battleCloseRebase40FB(h); CtBattlePcLadderWipe(h);     // C1/40FB-4114, C1/4119
                           battleStatusCloseService(h); }      // C1/411D-4131: scan all eleven, dispatch after each
  h->actCloseWiped = 0;
  // The action loop's exit posts #FF, once per action: the frame C1/40CE `LDA $9876 / BEQ loop` falls through,
  // C1/40D3 posts `$1E01 = FF / $1E00 = 18` with no pan write, then tears the action down. (What id $FF means to the
  // sound driver is not derived.)
  if (!h->actEndByScript && !h->actScriptEnd) {             // (a script-ended window posted it on its own exit frame)
    if (battleSfxPostScriptNoPan(h, 0x18, 0xFF) || !gBattleSndOn)
      if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "battlesfx f%d act-end id=FF (C1/40D3, no pan)\n", h->frames);
  }
  h->actEndByScript = 0; h->actEndRel = 0; h->actScriptEnd = 0; h->actEndHold = 0;
  if (statusFx) { h->actStatusFx = 0; battleStatusActClose(h); }   // C1/41BA's return: C1/AC85 -> C1/EC7F, the handler's tail
  if (h->actForced) { h->actForced = 0; s[BR_ACTION_NO_TARGET]++; }             // ...or FD/AB30's: FD/AB72 / AB9E `INC $AF23`
  h->actDropTech = 0;
}
// Advance the action window one render frame (called every post-intro frame, before the logic-tick gate): the death
// sounds, the popups and flashes, the action's script, and the window's close.
void battleAdvanceAction(CtBattleHost* h) {
  uint8_t* s = h->mem;
  battleActAge(h);
  if (!h->actActive) { battleActIdle(h); return; }           // no action -> no tech FX
  int rel = h->frames - h->actStart;
  int isPc = battleIsPc(h->actAttacker);
  battleActLoadFrames(h, rel);
  // A PC tech, a PC item and a scripted PC physical are always the interpreter's (their CE scripts); an enemy action is
  // when its CD script parsed. (animParsed is 0 for the PC kinds: battleAnimParse does not walk their scripts.)
  int ascDrives = isPc ? (h->actIsTech || h->actItemId > 0 || h->actPhysScript) : h->animParsed;
  // ---- The action's own script (battleAscArm/Tick), armed on the frame the staging pre-roll ends (battleActPreroll)
  // and ticked once per render frame; its 69/6A opcodes own the victim flash, the fallback below otherwise.
  battleActScripts(h, rel, isPc);
  battleActCloseTail(h, rel);
  battleActFlashProject(h, ascDrives);
  // Per-attacker visual strike offset (the fallback route): Crono melee (rel 29) / his crit anim 0x01 (rel 87,
  // battle_crit.md sec. C.2) / Marle crossbow (rel 67, char id 1) / GATO claw (rel 27).
  int strikeRel = isPc ? (s[BR_PARTY_CHAR_ID + h->actAttacker] == 1 ? CT_MARLE_STRIKE
                          : (h->actCrit ? CT_CRONO_CRIT_STRIKE : CT_CRONO_STRIKE))
                       : CT_GATO_STRIKE;
  int animRel   = isPc ? CT_CRONO_WINDOW : CT_GATO_WINDOW;      // animation length: swing/rear-up return-to-idle
  int spanRel   = h->actSpan;                                  // per-attack $A013 frozen span (stored at dispatch);
                                                                //   the HP apply lands on the span's last frame.
  battleActWeaponSound(h, rel, isPc);
  battleSkeleton(h, rel);                                       // Crono pose+offset (auto-idles past the table clamp)
  battlePcAtkTick(h, rel);                                      // advance his run-to-victim / spring-home foot
  // Once a PC route is armed, the victim flash, the ShowDamage popup and the span end are arrival-anchored (op 18 /
  // the leap park the script for the whole travel; battle_pc_attack_sequencing.md sec. 4, battle_crit_timeline.md
  // sec. 5). While the arrival is still unknown (mid-walk) nothing downstream may fire.
  if (h->pcAtkAnchored) {
    if (h->pcAtkArrRel < 0) { strikeRel = INT_MAX; spanRel = INT_MAX; animRel = INT_MAX; }
    else {
      strikeRel = h->pcAtkArrRel + (h->actCrit ? CT_CRONO_CRIT_STRIKE : CT_PC_ATK_FLASH);
      spanRel   = h->actSpan;                                   // set on the arrival frame (melee) / at arm (crit)
      animRel   = (h->pcAtkRetEndRel >= 0) ? h->pcAtkRetEndRel + CT_PC_ATK_IDLE : INT_MAX;
    }
  }
  h->fxEnemyRearup = (!isPc && rel < animRel) ? 1 : 0;          // GATO rear-up only during its anim phase; idle
                                                                //   for the rest of the frozen span (the host)
  if (!h->actApplied && rel >= strikeRel) battleActStrike(h, isPc, ascDrives);
  battleActFlurryFlash(h, rel, isPc, ascDrives);
  // Late popup spawn, fallback only (battle_span_emergence.md sec. 5): birth = span end - CT_FX_POPUP_LIFE - the
  // end tail (CT_ACT_TAIL_PC / _ENEMY), so the number ages out just before the span-end HP write. One-shot
  // (popupSpawned, reset at dispatch); an action whose parsed script carries no 50 stays popup-free. An interpreted
  // script shows its numbers from its own op 0x50 (battleAscTick) instead.
  if (!h->popupSpawned && !h->ascLoaded && rel >= spanRel - (CT_FX_POPUP_LIFE + (isPc ? CT_ACT_TAIL_PC : CT_ACT_TAIL_ENEMY))) {
    if (h->actMiss || !h->animParsed || h->animHasShowDmg) battleSpawnActionPopups(h, 0);   // the op-50 gate
    else h->popupSpawned = 1;
  }
  if (h->fxKnockTarget >= 0 && rel >= animRel) { h->fxKnockTarget = -1; }  // the struck marker ends at the
                                                                       //   anim's end, not the longer frozen-span end
  if (rel >= spanRel) battleActSpanEnd(h, isPc);
}
// C1/4093-40A6 + CC/F156 + C1/4310 -> C1/45BB: the run-off's action opens as a PC tech does, minus the queue. The WRAM
// half (the roles and the config) is shared with the status timers' action 7F (C1/895B too); returns the actor.
static int battleC1ActionRoles(CtBattleHost* h) {
  uint8_t* s = h->mem; long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  s[BR_SCRIPT_MASK_WORD2] = s[BR_ACTION_HDR_FLAGS] & 0x40;                                    // C1/4093-4099 (0: the word-1 dispatch)
  s[BR_ACTION_ACTIVE] = 1;                                                   // C1/40A6
  // CC/F156-F1E6 with C1/895B's bytes: $A014 = $AE91 (seat 0); $A015/$A016 = $AE97/$AE98 (FF from C1/BFAA) -> for an
  // actor < 3 the co-actor table CC/FBC8[actor*2]; the 16-bit $AE95 = $8000 carries on the first ASL -> $A017 = 00,
  // $A018 = FF, and $AC5C/$AC5D the same; the $AE99 list is empty; the home file $99AF/$99B2 = the three roles' live feet.
  int actor = s[BR_ACTION_ACTOR];
  s[BR_ACTION_ROLES] = (uint8_t)actor; s[BR_ACTION_ROLES + 1] = s[BR_COACTOR_SEAT]; s[BR_ACTION_ROLES + 2] = s[BR_COACTOR_SEAT + 1];
  if (actor < 3 && rom) {
    if (s[BR_ACTION_ROLES + 1] & 0x80) s[BR_ACTION_ROLES + 1] = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + actor * 2));
    if (s[BR_ACTION_ROLES + 2] & 0x80) s[BR_ACTION_ROLES + 2] = CtRomByte(rom, 0x400000L, (long)(ROM_ROLE_COACTOR_TBL + actor * 2 + 1));
  }
  battleRoleVictims(s);                                             // CF186-CF1C9
  for (int k = 0; k < 3; k++) { int c = s[BR_ACTION_ROLES + k];             // CF1CC-CF1E5
    if (!(c & 0x80) && c < 11 && h->mvInited) { s[BR_ROLE_HOME_X + k] = (uint8_t)BT_LIVEX(h, c); s[BR_ROLE_HOME_Y + k] = (uint8_t)BT_LIVEY(h, c); } }
  // C1/4310 -> the $AE92 = 2 entry of C1/7A63 -> C1/45BB: the PC-tech config CD/45A6[$AE93*7] and the three table
  // words (D1/0060, CD/692C, CD/656E), then the script pointer CD/5EF0[$9877*2] -> $9878.
  int id = s[BR_ACTION_ID];
  if (rom) {
    long cfg = (long)ROM_PC_TEC_ANIM_CFG + (long)id * 7;
    s[BR_ANIM_SELECTOR] = CtRomByte(rom, 0x400000L, (long)(cfg)); s[BR_ANIM_SHEET_IDX_A] = CtRomByte(rom, 0x400000L, (long)(cfg + 1)); s[BR_ANIM_SHEET_IDX_B] = CtRomByte(rom, 0x400000L, (long)(cfg + 2)); s[BR_ANIM_PACKET_IDX] = CtRomByte(rom, 0x400000L, (long)(cfg + 3));
    s[BR_ANIM_PALETTE_IDX] = CtRomByte(rom, 0x400000L, (long)(cfg + 4)); s[BR_ANIM_SET_IDX] = CtRomByte(rom, 0x400000L, (long)(cfg + 5)); s[BR_ANIM_FX_PROGRAM] = CtRomByte(rom, 0x400000L, (long)(cfg + 6));
    long a = (long)ROM_D1_ANIM_WORD_TBL + s[BR_ANIM_PACKET_IDX] * 2;  s[BR_ANIM_PACKET_PTR] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_PACKET_PTR + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
    a = (long)ROM_CD_ANIM_WORD_TBL2 + s[BR_ANIM_PALETTE_IDX] * 2;      s[BR_ANIM_PALETTE_TBL] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_PALETTE_TBL + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
    a = (long)ROM_CD_ANIM_WORD_TBL3 + s[BR_ANIM_SET_IDX] * 2;      s[BR_ANIM_SET_PTR] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_SET_PTR + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
    a = (long)ROM_PC_TEC_ANIM_TBL + s[BR_ANIM_SELECTOR] * 2;        s[BR_ANIM_SCRIPT_PTR] = CtRomByte(rom, 0x400000L, (long)(a)); s[BR_ANIM_SCRIPT_PTR + 1] = CtRomByte(rom, 0x400000L, (long)(a + 1));
  }
  return actor;
}
void battleFleeOpenAction(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int actor = battleC1ActionRoles(h);
  int id = s[BR_ACTION_ID];
  // The host's action record: the actor is role 0, the "victim" role 3 = $A017. No damage, popup or strike: the script
  // has no ShowDamage, and the flee end writes back through C1/8212's chain, not an action's hit path.
  h->actActive = 1; h->actAttacker = actor; h->actTarget = (s[BR_ACTION_ROLES + 3] & 0x80) ? -1 : s[BR_ACTION_ROLES + 3];
  h->actIsTech = 1; h->actTechId = id; h->actItemId = 0;
  h->actCrit = 0; h->actMiss = 0; h->actValue = 0;
  h->actTgtN = 1; h->actTgtList[0] = h->actTarget; h->actTgtVal[0] = 0;
  h->actApplied = 1; h->popupSpawned = 1; h->sfxAtkPosted = 2;
  h->pcAtkAnchored = 0; h->pcAtkMvActive = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;
  h->actStart = h->frames; h->actSpan = 0x7FFF; h->actEndByScript = 1; h->actEndRel = 0; h->ascLoaded = 0;
  battleTrace(h, "run-off-open");
}
// C1/40A6 for a status timer's action 7F (battleStatusActStage staged C1/895B two frames ago): the same roles and config
// as the run-off (actor $AE91 = 0, $A017 = 0 from $AE95 = $8000; CD/45A6[7F] = `7F 61 00 01 00 00 FF`). The action then
// runs as a PC tech's does: the script armed where the pre-roll ends (21 for a $987C = FF config), closed by its op 01
// plus C1/4138's walk of $AC5C (00 FF: a PC in the list, three more waits). No turn is taken: the close reloads no ATB.
void battleStatusActOpen(CtBattleHost* h) {
  uint8_t* s = h->mem;
  battleOpenPass40A3(h);                                           // C1/40A3 JSR C1/10FA (C1/40A6 inside the roles)
  int actor = battleC1ActionRoles(h);
  h->actActive = 1; h->actAttacker = actor; h->actTarget = (s[BR_ACTION_ROLES + 3] & 0x80) ? -1 : s[BR_ACTION_ROLES + 3];
  h->actIsTech = 1; h->actTechId = s[BR_ACTION_ID]; h->actItemId = 0; h->actPhysScript = 0;
  h->actCrit = 0; h->actMiss = 0; h->actValue = 0;
  h->actTgtN = 1; h->actTgtList[0] = h->actTarget; h->actTgtVal[0] = 0; h->actTgtApply[0] = 0;
  h->actApplied = 1; h->popupSpawned = 1; h->sfxAtkPosted = 2;
  h->pcAtkAnchored = 0; h->pcAtkMvActive = 0; h->pcAtkArrRel = -1; h->pcAtkRetEndRel = -1;
  h->actStart = h->frames; h->actSpan = 0x7FFF; h->actEndByScript = 0; h->actScriptEnd = 0; h->actEndRel = 0;
  h->actEndHold = 0; h->ascLoaded = 0; h->actStatusFx = 1;
  battleTrace(h, "status-act-open");
}
