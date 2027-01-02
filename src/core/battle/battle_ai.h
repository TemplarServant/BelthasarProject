// battle_ai.h - what battle.c uses from battle_ai.c. Private to the battle module.
#ifndef CT_BATTLE_AI_H
#define CT_BATTLE_AI_H
#include "battle_internal.h"

                                                                          // itself a bank-CC address (AI
                                                                          // script data 0x0C8D08-0x0CCBC8,
                                                                          // L2.1) -- flat = 0x0C0000|ptr16.
// battle_counter_gating.md fix C: the attack-B dispatch delay after the qualifying PC hit (sec. 3: span end ->
// the executor's reaction, condition eval and decode -> C1/40A6). Timer-independent.
#define CT_BATTLE_COUNTER_DELAY 2

// The enemy turn's processing frames (battle_ai_interp.md sec. 7). ATB-0 only flags ready; the scanner walks the
// boot-shuffled $B163 turn order (C1/847E: cursor $B179+0xC counting down, one entry per battle tick, reload
// $AEC7); a mode-1 (approach) enemy also needs the $9826 arrival latch (C1/84A3-84BB). The turn then runs C1/4058
// inside the handler, and C1/4058 -> C1/40A6 `INC $A013` waits twice (C1/405F and C1/40A0 `JSR C1/007E`; C1/10FA
// between them only drains CD/0009). The main loop is suspended meanwhile: no head, no iteration, no mover.
#define CT_BATTLE_ENEMY_THINK 2

// =================================================================================================
// The eval, as the ROM walks it (C1/8C09 -> C1/AFD2 -> the C1/B80D condition handlers -> C1/8C3E;
// battle_ai_interp.md sec. 19). The walk is a machine over WRAM and leaves its traces there: the direct page
// ($00-$10, which C3/02DD folds into the seed after the battle), the candidate lists, $AF24, $B1CF,
// $B239/$B242/$B24A/$B263 and the script cursor $B1D2. `ct --sweepaieval` checks it against the oracle from
// seeded battle WRAM up to the first commit that commits (C1/8C53).
//
// The walk (C1/AFD2). $B1D2 = $B1D0 = CC/8B08[id]; a section is one or two 4-byte conditions, an $FE, the entries, an
// $FE; block 1 ends at an $FF. Per section: $AF24 = 0; $B1CF = 1 when a second condition follows (+4 is not $FE);
// C1/B4AA (a status that swaps the script: $B1D2 = CC/8D08 or CC/8D1E); condition 1 at $B1D2, condition 2 at $B1D0+4
// when $B1CF is still set; $B24A,X = $AF24. $AF24 = 0 ends the walk. Otherwise $B242,X = FF, the cursor is scanned to
// the section's end (from the condition area unless $AF24 = 2, whose commit already moved it into the entries) and the
// next section starts, $B263,X counting them. At the end $B263,X = 0.
//
// A condition handler either fails ($AF24 = 1) or commits: most call C1/AEFD then C1/8C3E. C1/AEFD is the two-condition
// handshake: on the first of two it sets $B1CF = 80 (and $AED8 = the winner) and C1/8C3E returns at once; on the second
// it clears $B1CF and the commit runs. Handlers that call C1/8C3E without C1/AEFD (04-07, 0A, 11-17, 19-22) commit on
// the first of two conditions straight away, and the walk still runs the second one.
// Note: several handlers read past what they validated (18's `LDA $AECC,X` with X left on the previous entry's seat*2,
// C1/AE21's count-1 arm that takes the count itself as the seat, 01's dead test on +$1E's bit 7 through a 16-bit read
// of +$1D); they are ported as the ROM runs them.
//
// Not ported: condition 0F (C1/2986's sub-mode 08, C1/2C02's path test; in no script) and 0E's sub-modes 08 and up
// (0C 0D 0E 10 1F run aiPos2986); resolvers 05/06/07/17 have only the live host's wrapper (battleAiTarget). A walk
// that meets one is flagged: the sweep excuses the case, the live battle closes the condition (a resolver's list
// empty) and traces it.
typedef struct BtAi {
  CtBattleHost* h;            // the live battle; NULL under --sweepaieval
  uint8_t* s;                 // the battle's WRAM ($7E at 0, $7F at 0x10000): DB = $7E, D = 0 throughout
  const uint8_t* rom;
  int sweep;                  // stop at the first commit that commits (C1/8C53)
  int stopped;
  int unported;               // 1 = a resolver, 2 = a condition (C1/0003 / beyond the table), 4 = an eval handler,
                              // 8 = a turn handler (C1/B88D) not ported (03-06, 08, 0E: RTS with $B3B8 stale; 05)
  int msg;                    // a turn handler's JSL CD/0033: its A (the message / the tech's name), 0 = none
  const uint8_t* c1dd;        // --sweepaieval phase 5: what the stubbed C1/C1DD leaves ($AF23, $AD8D, $AD8E[0..A])
} BtAi;

#define AIFAIL()   do { s[BR_AI_COMMIT_STATE] = 1; return; } while (0)

#define AICOMMIT() do { aiCommit(c); if (c->stopped) return; } while (0)

#define BT_AI_ACT_HDR 0x40                                        // battleAiTurn's verdict for $B3B8 = 1 (C1/AC57 at once)

void battleAiTraceUnknown(CtBattleHost* h, const char* what, uint8_t op);
void battleAiTargetClear(uint8_t* s);
unsigned battlePosMetric(uint8_t* s, int x, int y, unsigned thr);
int battleAiPosScan(CtBattleHost* h, int self, int mode);
void battleRedirectInit(uint8_t* s);
int battleTargetRedirect(const uint8_t* s, int seat);
void battleTargetMask(uint8_t* s);
int battleTargetRevalidate(uint8_t* s, const uint8_t* rom);
void battleAiAdvance(CtBattleHost* h, int slot);
void aiCommit(BtAi* c);
void battleAiEvalAll(CtBattleHost* h);
void battleAreaBand25A3(CtBattleHost* h);
void battleAreaRadius2701(CtBattleHost* h);
int battleAreaC586(CtBattleHost* h, int area, int v3A, int pcAtk, int pcTgt);
int aiAD35(uint8_t* s, int carry);
int battleAiTurn(CtBattleHost* h, int slot, int* tgt);
int battleCounterTurn(CtBattleHost* h, int k, int v, int by, int* tgt);

#endif
