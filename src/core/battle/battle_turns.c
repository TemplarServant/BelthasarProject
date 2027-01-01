// battle_turns.c - whose turn it is: the random numbers, the ATB, the ready queue, the cursor over the targets.
#include "battle_ram.h"
#include "romview.h"
#include <stdlib.h>
#include "battle_core_priv.h"

// ---- The main loop's iteration: two frames (oracle_logical_frames.md sec. 4 and "Source notes") ----
// C1/8120-8345: the idle tick C1/106E waits twice (C1/109D, C1/10BD), then the tail and the next head. $E5 is 1 through
// wait 1 and 0 through wait 2. Below: the menu-nav auto-repeat in logic ticks (battle_hud addendum 2 sec. B; not derived
// for the two-frame iteration).
#define CT_BATTLE_NAV_DELAY  6    // ticks before auto-repeat starts (~15 real frames)
#define CT_BATTLE_NAV_REPEAT 2    // ticks between auto-repeat moves (~5 real frames)

int battleBlock(int idx) {                                 // combatant idx -> $7E block base
  return idx < 3 ? (int)(0x5E2Du + (unsigned)idx * 0x80u) : (int)ENEMY_BLOCK(idx - 3);
}
int battleIsPc(int idx) { return idx < 3; }
int battlePresent(const uint8_t* s, int idx) {
  if (idx < 0 || idx >= 11) return 0;
  if (idx < 3) return !(s[BR_PARTY_CHAR_ID + idx] & 0x80);                  // party roster slot occupied
  return s[BR_ENEMY_ALIVE_ID + (idx - 3)] != 0xFF;                           // enemy alive-list (FF = dead/absent)
}
// FD/B807-B850 reload builder: $B158[a] = 105 - 6*speed + CC2E31[(speed-1)+(bs&7)*16], speed clamped to 16.
// speed = block+0x38 (FD/B807 reads $0038,X), not +0x0D, the menu-display speed byte.
int battleReload(const uint8_t* rom, int speed, int bs) {
  if (speed > 16) speed = 16;  if (speed < 1) speed = 1;
  int t = rom ? CtRomByte(rom, 0x400000L, (long)(ROM_RELOAD_TBL + (speed - 1) + (bs & 7) * 16)) : 0;
  return 105 - 6 * speed + t;
}

// C1/AF22, the battle RNG: returns a number in [X, A) with X the base, and leaves state behind; three of its
// early exits do not advance $26. The value is the remainder C1/C92A leaves in $32, whose 32-bit dividend
// keeps the previous divide's $2E. The ROM trace is in disasm/notes/battle_loop.md "The RNG routine C1/AF22";
// `ct.exe --sweeprng` checks it. `maxv` is one less than the ROM's A: battleRng(n) is rand(0..n), so count = n + 1.
int battleRngBase(uint8_t* s, const uint8_t* rom, int maxv, int base) {
  if (!rom || maxv < -1) return 0;   // maxv == -1 is the ROM's A = 0, which has state: AF24/AF35
  int count = maxv + 1;                              // the ROM's A at entry is a count, not a max
  uint8_t idx = s[0x26];
  int r = CtRomByte(rom, 0x400000L, (long)(ROM_RNG_TBL + idx));
  if (count > 0xFF) {                                // the ROM's A is one byte; a wider range has no ROM
    s[0x26] = (uint8_t)(idx + 1);                    //   shape to copy, so leave the state alone there
    return r % count;
  }
  int save2C = s[0x2C] | (s[0x2D] << 8);             // AF28 LDX $2C / AF2A PHX
  s[0x25] = (uint8_t)base;                           // AF24 STX $25
  int out;
  if (base == 0xFF) out = count;                     // AF2F / AF31 / AF33 -- A comes back untouched
  else {
    s[BR_RNG_DRAW_COUNT] = (uint8_t)count;                      // AF35 STA $B31E
    if (s[BR_BATTLE_FLAGS] & 0x20) out = base;                // AF3B BIT #20 / AF3F TXA
    else if (count == 0) out = 0;                    // AF45 / AF47   (unreachable here: count >= 1)
    else if (count == base) out = count;             // AF49 CMP $25 / AF4B BEQ
    else {
      int div = (count - base) & 0xFF;               // AF4F SEC / AF50 SBC $25
      if (div == 0xFF) out = r;                      // AF52 / AF54 / AF56 -- raw byte, and no INC $26
      else {
        s[0x2A] = (uint8_t)div; s[0x2B] = 0x00;      // AF5C STA $2A / AF5E STZ $2B
        s[0x28] = (uint8_t)r;   s[0x29] = 0x00;      // AF60-AF67 the dividend, zero-extended
        // Note: carry 0. AF4F's `SEC / SBC $25` sets it, but AF52's `CMP #FF` clears it again, so the
        // divide's first `ROL $28` shifts in a zero.
        battleDiv32(s, 0);                           // AF69 JSR C1/C92A
        out = (s[0x32] + base) & 0xFF;               // AF6C LDA $32 / AF6E CLC / AF6F ADC $25
        s[0x26] = (uint8_t)(idx + 1);                // AF71 INC $26 -- only on this path
      }
    }
  }
  s[0x2C] = (uint8_t)save2C; s[0x2D] = (uint8_t)(save2C >> 8);   // AF75 PLX / AF76 STX $2C
  { static int rt = -1; if (rt < 0) { const char* e = getenv("CT_BATTLE_RNGTRACE"); rt = (e && *e) ? 1 : 0; }
    if (rt) fprintf(stderr, "battlerng idx=%02X raw=%02X count=%d base=%d -> %d\n", idx, r, count, base, out); }
  return out;
}
// Most call sites reach AF22 with X = 0 (C1/DC64's `TDC / TAX`); battleTargetRevalidate's D677 uses base 3.
int battleRng(uint8_t* s, const uint8_t* rom, int maxv) { return battleRngBase(s, rom, maxv, 0); }
// C1/AF79 crit RNG: the same table FD/BA61 as C1/AF22 but its own index $B3E6, which the $26 stream never
// touches (battle_crit.md sec. A.3). Advances once per PC physical (writer C1/AFCC).
int battleRngCrit(uint8_t* s, const uint8_t* rom, int maxv) {
  if (maxv <= 0 || !rom) return 0;
  uint8_t idx = s[BR_CRIT_RNG_INDEX];
  int r = CtRomByte(rom, 0x400000L, (long)(ROM_RNG_TBL + idx));
  s[BR_CRIT_RNG_INDEX] = (uint8_t)(idx + 1);
  return r % (maxv + 1);
}
int battleFirstEnemy(const uint8_t* s) {    // first alive enemy combatant idx (the PC's target)
  for (int slot = 0; slot < 8; slot++) if (s[BR_ENEMY_ALIVE_ID + slot] != 0xFF) return 3 + slot;
  return -1;
}
// ---- Multi-enemy target-select nav (battle_scenario2.md T3) ----
// The selector $9614 indexes the compacted list $99C0 that C1/20A9 -> C1/2045 rebuilds on every pass: X = 3..0A, present
// (`$96F5,X`), `$9FF7,X` bit 7, `$A0A8,X` (not for group 04) and `$A09B,X` clear; C1/27C5 compacts. Returns the count.
// battle_target_nav_order.md sec. 5.
int battleEnemyList(const uint8_t* s, int* list) {
  int n = 0, g = s[BR_TARGET_GROUP] & 0x7F;
  for (int x = 3; x < 0x0B; x++) {
    if (!s[BR_PRESENT + x] || (s[BR_HIDDEN + x] & 0x80) || (s[BR_TARGET_DELISTED + x] && g != 0x04) || s[BR_EQUIP_STOLEN + x]) continue;
    list[n++] = x;
  }
  return n;
}
// The enemy under the cursor: the list's entry `$99C0[$9614]` (C1/207E) -- -1 when the index is past the list's end
// (the ROM's FF entry: C1/1FD9 raises `$9613` and the pass cancels the select, C1/1564).
int battleEnemyCursor(const uint8_t* s) {
  int list[8], n = battleEnemyList(s, list), i = s[BR_TARGET_CURSOR];
  return i < n ? list[i] : -1;
}
int CtBattleEnemyCursor(const uint8_t* mem) { return battleEnemyCursor(mem); }
// C1/176C / C1/1786 (and C1/27FA / C1/2814 behind C1/282D): `INC / DEC $9614`, wrapping 0B -> 0 / FF -> 0A,
// until `$99C0,X` is not FF, over the list C1/1F79 has just rebuilt. No entry at all: no move (C1/282D).
void battleTargetNav(uint8_t* s, int dir) {
  int list[8], n = battleEnemyList(s, list), i = s[BR_TARGET_CURSOR];
  if (!dir || !n) return;
  do {
    i += dir;
    if (i == 0x0B) i = 0;
    else if (i < 0) i = 0x0A;
  } while (i >= n);
  s[BR_TARGET_CURSOR] = (uint8_t)i;
}
// The PC dispatch target = the cursor's enemy (T3.3; C1/1703 takes `$A62D[0]`, which C1/207E / C1/176C set
// to the same entry). Falls back to the first eligible enemy if the index is past the list at dispatch time
// (a port guard, so a turn never lands on a dead target).
int battleSelectedEnemy(const uint8_t* s) {
  int t = battleEnemyCursor(s);
  if (t >= 0) return t;
  int list[8];
  return battleEnemyList(s, list) ? list[0] : -1;
}
int battleLeadPc(const uint8_t* s) {         // lead living PC (the enemy-AI target; dossier S4)
  for (int seat = 0; seat < 3; seat++)
    if (!(s[BR_PARTY_CHAR_ID + seat] & 0x80) && !(s[BR_COMBATANT_BLOCK + seat * 0x80 + 0x1D] & 0x80)) return seat;
  return -1;
}
int battleAlive(const uint8_t* s, int idx) {   // present and not dead (block+0x1D bit 7, C1/ED04)
  if (!battlePresent(s, idx)) return 0;
  return !(s[battleBlock(idx) + 0x1D] & 0x80);
}
// $B03A,X, the ATB's flag (C1/B947): 0 = stopped (C1/B2BB, C1/B0C9), 1 = runs, bit 7 = ran out (C1/826F-8274). Every
// reload re-arms it `LDA $B03A,X / BEQ / LDA #01 / STA $B03A,X` (C1/BCEE, BE2D, BEAA, BF27), so a stopped timer stays
// stopped; the enemy's own turn writes the 1 outright (C1/84E4). battle_boot_turns.md.
void battleAtbRearm(uint8_t* s, int idx) {
  if (s[BR_ATB_FLAG + idx]) s[BR_ATB_FLAG + idx] = 0x01;
}
// The reload, `LDA $B158,X / STA $AFAB,X / JSR C1/BD6F` (C1/84DE, C1/BCE8, C1/BDE9 / BE65 / BEE2, C1/E658). C1/BD6F:
// haste ($5E4D,Y | $5E52,Y bit 7) halves, slow ($5E4B,Y bit 5) doubles (carry -> FF), 0 -> 1, and a PC's $99DD,X =
// $9F22,X = $AFAB. battle_atb_reload.md, "Source notes".
void battleAtbLoad(uint8_t* s, int x) {
  int b = battleBlock(x);
  unsigned v = s[BR_ATB_RELOAD + x];
  if ((s[b + 0x20] | s[b + 0x25]) & 0x80) v >>= 1;
  if (s[b + 0x1E] & 0x20) { v <<= 1; if (v > 0xFF) v = 0xFF; }
  if (!v) v = 1;
  if (v != s[BR_ATB_RELOAD + x] && getenv("CT_BATTLE_TRACE"))       // only when haste / slow (or the 0 -> 1) changed it
    fprintf(stderr, "atbload cmb%d B158=%02X +20|25=%02X +1E=%02X -> AFAB=%02X (C1/BD6F)\n", x, s[BR_ATB_RELOAD + x],
            s[b + 0x20] | s[b + 0x25], s[b + 0x1E], v);
  s[BR_ATB_TIMER + x] = (uint8_t)v;
  if (x < 3) { s[BR_ATB_GAUGE_TIMER + x] = (uint8_t)v; s[BR_ATB_BAR_MAX + x] = (uint8_t)v; }
}

// ============================================================================
// Enemy AI interpreter (battle_interp_verify.md T1, part 2 P2.A). Pointer table CC/8B08[id*2] -> two
// $FF-delimited blocks (block 1 autonomous, block 2 when hit) -> alternating $FE-delimited sections
// (4-byte condition list / action list); the first satisfied condition wins and a persistent per-section
// cursor walks its action list, advancing by FD/BA4A[op] (ROM_AI_ACTION_LEN). The cursor skips move-only ops
// (op 00 -> C1/9810 arms $5E0D/$5E15 movement) until it lands on a substantive op (01 attack, 02 tech,
// 0F message, 10 revive), which is this turn's action, then advances past it (wrapping at $FE). Not derived:
// leading op 0x0A (Hetake block 2, C1/9978 = RTS), traced and skipped in battleOpenAction. Every byte is read
// from the loaded ROM at interpret time.
long aiFlat(int ptr16) { return 0x0C0000L | (ptr16 & 0xFFFF); }   // a decoded pointer value is

#undef AIFAIL
#undef AICOMMIT

// ---- PC ready queue, the ROM's fixed-slot model (C1/0560, C1/1224): $A6D9[k] = seat k when enqueued, else 0xFF;
// $A6DD = the head cursor ($95D5 = $A6D9[$A6DD]); $A6DE = the pending count. battle_hud_render.md addendum 3 sec. C/F,
// addendum 4 sec. G. The boot's CC/E30B-E336 (A = FF) fills the slots, $A6DD, $A6DF and $A6E0; $A6DE is CF/FB92's 00.
void battleQueueClear(uint8_t* s) {            // battle-start: every slot empty, no head cursor, count 0
  s[BR_READY_QUEUE] = 0xFF; s[BR_READY_QUEUE + 1] = 0xFF; s[BR_READY_QUEUE + 2] = 0xFF; s[BR_READY_QUEUE_HEAD] = 0xFF; s[BR_READY_QUEUE_COUNT] = 0;
  s[BR_READY_QUEUE + 3] = 0xFF; s[0x95D2] = 0xFF;                 // CC/E32D, CC/E31B: the same run's (the byte after the three slots; $95D2)
  s[BR_READY_HEAD_DRAWN] = 0xFF; s[BR_HUD_SEAT_ROTATION] = 0xFF;
  s[BR_PENDING_LIST] = s[BR_PENDING_LIST + 1] = s[BR_PENDING_LIST + 2] = s[BR_PENDING_LIST + 3] = 0xFF; s[BR_PENDING_COUNT] = 0;   // the pending list, empty (CC/E33F, the setup)
}
static int battleQueued(const uint8_t* s, int seat) { return seat >= 0 && seat < 3 && s[BR_READY_QUEUE + seat] != 0xFF; }
int battleQueueHead(const uint8_t* s) {        // the cursor's seat, -1 if the cursor's slot is empty
  int hd = s[BR_READY_QUEUE_HEAD];
  return (hd >= 0 && hd < 3 && s[BR_READY_QUEUE + hd] != 0xFF) ? s[BR_READY_QUEUE + hd] : -1;
}
// The enqueue is two steps (battle_menu_pass.md sec. 12). C1/1B19, at the ready moment: the seat goes on the pending
// list -- `$93EE + CC/FAF0[seat] |= 80`, `$95D6,$95DA := seat`, `$95DC,X := $9916,X`, `INC $95DA`, and the ready chime
// (C1/1B41, the caller's). Its box ($A6D9) is C1/1B67's, the first step of every menu pass (C1/10CE / 10ED / 1104):
// battleQueueBoxMove below.
void battleEnqueue(uint8_t* s, int seat) {     // C1/1B19-1B3E
  if (seat < 0 || seat >= 3 || s[BR_READY_QUEUE + seat] != 0xFF) return;   // C1/1B1C `LDA $A6D9,X / BPL` (boxed already)
  s[BR_CMD_RECORD + seat * 7] |= 0x80;                         // C1/1B21-1B2B (CC/FAF0 = seat x 7)
  { int x = s[BR_PENDING_COUNT]; if (x < 4) s[BR_PENDING_LIST + x] = (uint8_t)seat; }   // C1/1B2E-1B34
  s[BR_CMD_CURSOR + seat] = s[BR_CMD_CURSOR_SAVED + seat];                  // C1/1B37-1B3B: the seat's command cursor := its cursor memory
  s[BR_PENDING_COUNT]++;                                          // C1/1B3E
}
// C1/1B67-1BA9, the menu pass's first step: the pending list's head gets its box -- `STZ $9F38,X`, the Tech list's row and
// top back from its memory ($95DF,X := $A863,X, $95EB,X := $A866,X), `$A6D9,X := seat`, `$A6DF := FE` (the pass head
// rebuilds), the list shifted (`$95D6 := $95D7`, `$95D7 := $95D8`, `$95D9 := $95D8` -- as written), `DEC $95DA`,
// `INC $A6DE`, and the head cursor `$A6DD := X` only while it is negative.
void battleQueueBoxMove(uint8_t* s) {
  int x = s[BR_PENDING_LIST];
  if (x & 0x80) return;                                 // C1/1B6A BMI
  if (x > 2) return;
  s[BR_CMD_REC_KIND_BITS + x] = 0;
  s[BR_TECH_CURSOR + x] = s[BR_TECH_CURSOR_MEMORY + x]; s[BR_TECH_SCROLL + x] = s[BR_TECH_SCROLL_MEMORY + x];
  s[BR_READY_QUEUE + x] = (uint8_t)x; s[BR_READY_HEAD_DRAWN] = 0xFE;
  s[BR_PENDING_LIST] = s[BR_PENDING_LIST + 1]; s[BR_PENDING_LIST + 1] = s[BR_PENDING_LIST + 2]; s[BR_PENDING_LIST + 3] = s[BR_PENDING_LIST + 2];
  s[BR_PENDING_COUNT]--; s[BR_READY_QUEUE_COUNT]++;
  if (s[BR_READY_QUEUE_HEAD] & 0x80) s[BR_READY_QUEUE_HEAD] = (uint8_t)x;
}
// L/R cursor cycle (C1/1224: INC/DEC $A6DD, wrap 3, skip empty). dir = +1 next (right) / -1 prev (left);
// no other enqueued seat -> cursor unchanged.
void battleCursorCycle(uint8_t* s, int dir) {
  if (!dir) return;
  int hd = s[BR_READY_QUEUE_HEAD] < 3 ? s[BR_READY_QUEUE_HEAD] : 0;
  for (int g = 0; g < 3; g++) { hd = ((hd + dir) % 3 + 3) % 3; if (s[BR_READY_QUEUE + hd] != 0xFF) { s[BR_READY_QUEUE_HEAD] = (uint8_t)hd; return; } }
}
// Remove seat k (dispatch/death): clear its slot, count--, and if it was the cursor advance to the next
// enqueued seat (wrap-3 skip-empty; none left -> the cursor parks on an empty slot -> $95D5 becomes 0xFF).
void battleQueueRemove(uint8_t* s, int seat) {
  if (seat < 0 || seat >= 3 || s[BR_READY_QUEUE + seat] == 0xFF) return;
  s[BR_READY_QUEUE + seat] = 0xFF; if (s[BR_READY_QUEUE_COUNT] > 0) s[BR_READY_QUEUE_COUNT]--;
  if (s[BR_READY_QUEUE_HEAD] == (uint8_t)seat)
    for (int g = 0; g < 3; g++) { int hd = (s[BR_READY_QUEUE_HEAD] + 1) % 3; s[BR_READY_QUEUE_HEAD] = (uint8_t)hd; if (s[BR_READY_QUEUE + hd] != 0xFF) return; }
}

// ---- Menu-nav auto-repeat (battle_hud_render.md addendum 2 sec. B). Cursor $95DC in {0,1,2}: Down +1 mod 3
// (C1/1268/1275), Up -1 mod 3 (C1/1254/125E). The first press moves once; held, it waits CT_BATTLE_NAV_DELAY
// ticks, then moves every CT_BATTLE_NAV_REPEAT ticks. Called on a logic tick while a PC command window is open;
// the state lives in the host, reset per battle. ----
void battleNav(CtBattleHost* h, int seat, int upE, int dnE, int upH, int dnH) {
  uint8_t* s = h->mem;
  if (seat < 0 || seat >= 3) return;
  uint8_t* c = s + 0x95DC + seat;                       // C1/1250 / C1/1264: `$95DC,X` with X = $95D5, the chooser's own
  int edge = dnE ? 1 : (upE ? -1 : 0), held = dnH ? 1 : (upH ? -1 : 0);
  if (edge)      { *c = (uint8_t)(((*c + edge) % 3 + 3) % 3); h->navDir = edge; h->navRepeat = CT_BATTLE_NAV_DELAY; }
  else if (held && held == h->navDir) {
    if (--h->navRepeat <= 0) { *c = (uint8_t)(((*c + held) % 3 + 3) % 3); h->navRepeat = CT_BATTLE_NAV_REPEAT; }
  } else         { h->navDir = 0; h->navRepeat = 0; }
}

// ---- PC death: scheduling cleanup. A dead combatant (block+0x1D bit 7, C1/ED04) leaves the PC ready queue:
// every dead and enqueued seat goes through battleQueueRemove, which also moves the cursor off a dead head.
// His timer already stops (the battleAlive gate in step C). Note: this rule is extrapolated from $95D5 = queue
// head and the per-seat $A6D9 array (battle_loop.md S5); no oracle death frame pins it. ----
// C1/8570-8585: every seat's command record that is queued (`$93EE,X` bit 7: 81 from the ready moment, C1/8562 + C1/1B2B)
// goes into the pending latch `$B188,X`. The handler's tail (C1/860D) and an enemy entry (C1/84EC) read the latch.
// battle_menu_pass.md sec. 7.
void battlePendingLatch8570(uint8_t* s) {
  for (int k = 0; k < 3; k++) if (s[BR_CMD_RECORD + k * 7] & 0x80) s[BR_CMD_PENDING + k] = s[BR_CMD_RECORD + k * 7];
}
// C1/85D1-85D5 (seat 0; C1/85EA and C1/8603 for seats 1 and 2): the popped seat's command has run -- C1/B967 returned, at
// the action's end or at once for a command it dropped -- so its latch and its record's first byte are cleared. Seats 0 and 1
// then branch to C1/860D (C1/85D8, C1/85F1); seat 2's arm has no branch and falls into C1/860A, `JSR C1/883D`.
void battleTurnReturn85D1(CtBattleHost* h, int seat) {
  uint8_t* s = h->mem;
  if (seat < 0 || seat > 2) return;
  s[BR_CMD_PENDING + seat] = 0; s[BR_CMD_RECORD + seat * 7] = 0;
  if (seat == 2) battleDisabledSweep883D(h);
}
void battleRemoveDead(CtBattleHost* h) {
  uint8_t* s = h->mem;
  for (int seat = 0; seat < 3; seat++) {
    if (!battleAlive(s, seat)) {
      if (s[BR_READY_QUEUE + seat] != 0xFF) battleQueueRemove(s, seat);
      // battle_queue_death.md Q2 (the FD/A914 twin: death zeroes the confirmed-action record): his turn latch goes.
      // His committed entry stays in the confirm FIFO $99D4: the executor pops it with nothing to run, a pass of its
      // own (battleDispatchScheduled, C1/85C2-85C8).
      s[BR_CMD_PENDING + seat] = 0;                                 // FD/A931 STZ $B188,X
    }
  }
}

// ============================================================================
// Battle-end / empty-target-set UI teardown (battle_end_ui_teardown.md). The ROM tears the command UI down at
// two independent moments, by two routines, and gates the state, never the render: the hand OBJ is not emitted
// once $9609 == 0, and C1/1C3A repaints the command strip from $95D5 (via C1/0C2D).
//
// (1) The target hand closes on its own when the eligible-target set empties (not a battle-end rule): the menu pass's
//     C1/1561 re-runs C1/1F79, which raises $9613 = 0xFF (C1/1FD9) when nothing is lit, and takes the cancel tail. It is
//     battleEnemyTargetPass + battleEnemyTargetEmpty (battle_command.c), on the one list C1/2045-2076 builds
//     (battleEnemyList). The alive list $AF02 has no part in it: an enemy that leaves by its own action is off $AF02
//     while its action still runs, and the hand stays on it.
// (2) The command menu, the ready queue and the current actor are torn down by C1/1BAA, called once per party
//     seat, on all three outcomes: victory via C1/356D (C1/358B/3593/359B, one frame apart through C1/007E, then
//     the $95D5 = 0xFF force at C1/35A1-35A3 and the C1/0C2D repaint), defeat via C1/8143 `JSR C1/B7F2` and flee
//     via C1/820A (C1/B7F2: `LDA #02 / JSR C1/0003` -> dispatch table[2] = C1/1BAA).
void battleQueueRemoveTeardown(CtBattleHost* h, int seat) {   // == C1/1BAA
  uint8_t* s = h->mem;
  if (s[BR_READY_QUEUE + seat] == 0xFF) {                              // 11BB1 BPL: no box -- maybe still pending (C1/1BB6-1BD5):
    for (int x = 0; x < 3; x++) if (s[BR_PENDING_LIST + x] == (uint8_t)seat) {   //   found -> the rest shifted down, DEC $95DA
      for (int y = x; y < 3; y++) s[BR_PENDING_LIST + y] = s[BR_PENDING_LIST + 1 + y];
      s[BR_PENDING_COUNT]--; break;
    }
    return;
  }
  if (s[BR_READY_QUEUE_COUNT] > 0) s[BR_READY_QUEUE_COUNT]--;                              // DEC $A6DE            (C1/1BD6)
  if (seat != (int)s[BR_CURRENT_CHOOSER]) {                                // not the current chooser (11BDE-11BEB):
    s[BR_READY_QUEUE + seat] = 0xFF; s[BR_READY_HEAD_DRAWN] = 0xFE;                 //   dequeue only, then C1/1C33:
    battleHudChromeBase(s); s[BR_TECH_LIST_BUILDING] = 0; return;             //   `JSR C1/1C3A / STZ $A862`
  }
  s[BR_MENU_SUBMODE_STASH] = 0;                                               // STZ $A86B            (C1/1BF6)
  s[BR_TARGET_SELECT_OPEN] = 0;                                               // STZ $9609            (C1/1BFC)
  s[0x960E] = 0;                                               // STZ $960E            (C1/1BFF)
  s[BR_TARGET_CURSOR] = 0;                                               // STZ $9614            (C1/1C02)
  s[BR_MENU_SUBMODE] = 0;                                               // STZ $95DB            (C1/1C05)
  s[BR_ATB_WAIT_FREEZE] = 0;                                               // STZ $99E0            (C1/1C08)
  s[BR_READY_HEAD_DRAWN] = 0xFE;                                            // LDA #FE / STA $A6DF  (C1/1C0B)
  s[BR_READY_QUEUE + seat] = 0xFF;                                     // dequeue              (C1/1C15)
  // C1/1C18-1C2B: `TDC / TAX / LDA $A6D9,X / STA $A6DD / STA $95D5 / BPL / INX / CPX #3` -- the first queued slot
  // from slot 0, not the old cursor's (which the store above just emptied).
  { int nh = 0xFF;
    for (int x = 0; x < 3; x++) if (!(s[BR_READY_QUEUE + x] & 0x80)) { nh = s[BR_READY_QUEUE + x]; break; }
    s[BR_READY_QUEUE_HEAD] = s[BR_CURRENT_CHOOSER] = (uint8_t)nh; }                     //   ($A6DD C1/1C1D+1C20 / $95D5 C1/1C2D+1C30)
  battleHudChromeBase(s);                                      // C1/1C33 JSR C1/1C3A (the frames' base, not posted)
  s[BR_TECH_LIST_BUILDING] = 0;                                               // STZ $A862            (C1/1C36)
  h->techOpen = 0; h->itemOpen = 0;                            // our analog of the C1/11BED-11BF9 submenu clear
}
