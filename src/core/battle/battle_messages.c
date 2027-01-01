// battle_messages.c - the boxes of a name and of a command's message.
#include "battle_ram.h"
#include "bank7f_ram.h"
#include "romview.h"
#include <stdlib.h>
#include "field_ram.h"
#include "menu_ram.h"
#include "battle_core_priv.h"

// Drain the enemy think handshake (battle_pacing_v2.md fix B), the idle between ready and the action window opening;
// on expiry battleArrive opens the deferred dispatch. Held while another window animates.
// The enemy tech's name box: CD/0033 -> CD/0295, JSL'd by the op-02 turn (C1/9B35) and op 0F's (C1/9E63) with A = the
// id, inside the turn, before C1/4058 (`$020D-$020F := CC:CBC9`; nothing more when `$CE17` already holds the id). From
// the decision frame D: $CCEC = 10 at D + 2, $CCEB and $CE17 at D + 10, C1/4058 at D + 11 (C2/0009's render is NMI-on
// CPU work: no frames under the rule, CLAUDE.md). Returns the frames the turn is held. battle_yakra.md sec. 4.
int battleNameBoxPost(CtBattleHost* h, int id) {
  uint8_t* s = h->mem;
  s[BR_NAME_BOX_UP]++;                                                     // CD/0295
  s[BR_MSG_TABLE_PTR] = 0xC9; s[BR_MSG_TABLE_PTR + 1] = 0xCB; s[BR_MSG_TABLE_PTR + 2] = 0xCC;            // CD/0298-02A1
  if (id == s[BR_NAME_BOX_ID]) return 0;                                   // CD/02A5 CMP $CE17 / BEQ ->02CA
  s[BR_NAME_BOX_ID_POSTED] = (uint8_t)id;                                         // CD/02AA
  s[BR_MSG_ID] = (uint8_t)id; s[BR_MSG_DWELL_ON] = 0; s[FR_TEXT_NUMBER_HEX] = 0;           // CD/025E-0264
  s[BR_MSG_DEST_PTR] = 0x00; s[BR_MSG_DEST_PTR + 1] = 0xB4; s[BR_MSG_DEST_PTR + 2] = 0x7E; s[MR_VWF_MODE] = 0;   // CD/0267-0272
  for (int a = 0xB400; a < 0xB800; a++) s[a] = 0;                  // CD/0239: $B3FE + X (X = 80..2) in eight $80 stripes
  battleMsgVwfBegin(h);                                            // CD/0278 JSL C2/0003
  battleMsgVwfRun(h, 0x40);                                        // CD/027C-0282: `LDA #40 / STA $0213 / JSL C2/0009`
  h->nameBoxT = 0;
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "namebox f%d post id=%02X (CD/0295, CC:CBC9)\n", h->frames, id);
  return 11;                                                       // 2 (CD/3E7D x2) + 8 (CD/3E3B) + 1 (CD/3E75)           
}
void battleNameBoxFrame(CtBattleHost* h) {
  uint8_t* s = h->mem;
  int t = ++h->nameBoxT;
  if (t >= 3 && s[BR_MENU_PASS_REQ]) { s[BR_MENU_PASS_REQ] = 0; s[BR_GROUP_UPLOAD_REQ] = 0; battleMenuPass(h, 0, "frozen"); }   // CD/3E78 JSL C1/0012 -> C1/10E3
  if (t == 2) { s[BR_MSG_WINDOW_PRESET] = 0x10; s[BR_TILEMAP_UPLOAD_REQ]++; }                   // CD/028C-0291
  if (t == 10) {                                                   // CD/02B8-02C4
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int idx = (s[BR_CONFIG_CURSOR_MEMORY] >> 3) & 7;                                // CD/01A5
    s[BR_MSG_DWELL_COUNT] = (rom && rl > (long)(ROM_MSG_DWELL_TBL + idx)) ? CtRomByte(rom, 0x400000L, (long)(ROM_MSG_DWELL_TBL + idx)) : 0xA0;
    s[BR_NAME_BOX_ID] = s[BR_NAME_BOX_ID_POSTED]; s[BR_MSG_DWELL_ON]++;
  }
  if (t >= 11) h->nameBoxT = -1;                                   // CD/02C7's wait returned: RTL -> C1/4058
}

// C1/BC1E-BC46, a PC tech's command after its action returned (`JSR C1/AC57`): `LDA $B3BF` -- the charm's marker (C1/E9D5)
// -- 0 -> nothing; 01-7F (an item taken) -> `$7F0200 = $06` (the item, C1/EA5B), `LDA #03 / JSL CD/0021`, then
// `$A0B5,$B18B = 1`; FF (nothing to take) -> `LDA #0D / JSL CD/0021`; FE (the roll missed) -> nothing. The message is
// CD/01B3's, inside the command: C1/BC4A on (the FD/ACEE, C1/BDB3's reloads, C1/BCF8, the return into C1/85D1) waits
// for its RTL. A forced action (FD/AB30) and a tech dropped before its action (C1/BB8B -> C1/BC5A) do not come here.
// battle_drop_charm.md, "The command's message".
int battleCmdMsgDue(const CtBattleHost* h, int isPc) {
  const uint8_t* s = h->mem;
  if (!isPc || h->actStatusFx || h->actCounter || h->actTechId <= 0 || h->actDropTech || h->actForced || h->actEndByScript) return 0;
  int m = s[BR_STEAL_MARKER];                                               // BC21
  return m != 0 && (m < 0x80 || m == 0xFF);                        // BC24 BEQ, BC26 BMI / BC40-BC42
}
void battleCmdMsgBC21(CtBattleHost* h, int atk) {
  uint8_t* s = h->mem;
  int m = s[BR_STEAL_MARKER];
  h->cmdMsgTook = m < 0x80;
  if (h->cmdMsgTook) g_btMsg7F[B7_TEXT_ARGS] = s[0x06];                   // BC28-BC2A
  battleMsg01B3Post(h, h->cmdMsgTook ? 0x03 : 0x0D);               // BC2E-BC30 / BC44-BC46
  h->cmdMsgT = 0; h->cmdMsgClose = -1; h->cmdMsgAtk = atk;
  if (getenv("CT_BATTLE_TRACE"))
    fprintf(stderr, "cmdmsg f%d post id=%02X B3BF=%02X item=%02X (C1/BC21 -> CD/0021)\n", h->frames, s[BR_MSG_ID], m, s[0x06]);
}
// A frame of that message; on CD/01B3's RTL the command goes on: C1/BC34-BC3B, then the close (C1/BC56 on).
int battleCmdMsgTick(CtBattleHost* h, int aHeld) {
  uint8_t* s = h->mem;
  if (!battleMsg01B3Frame(h, &h->cmdMsgT, &h->cmdMsgClose, aHeld)) return 0;
  h->cmdMsgT = -1;
  if (h->cmdMsgTook) s[BR_LOOT_PENDING + s[BR_CURRENT_ACTOR]] = 1;          // BC34-BC3B
  h->cmdMsgTook = 0;
  h->actAttacker = h->cmdMsgAtk;                                   // (the arm reads the turn's actor)
  battleCounterArmROM(h, h->cmdMsgTgtN, h->cmdMsgTgt);            // C1/8626-8704, the counter path's arm (after C1/85D1)
  h->actAttacker = -1;
  if (!battleTurnTail(h, h->cmdMsgAtk, 1, 0, 0)) battleShowRecordsClear(s);   // C1/BC56 JSL FD/ACEE, C1/BC5A, C1/BCF8, C1/85D1
  if (getenv("CT_BATTLE_TRACE")) fprintf(stderr, "cmdmsg f%d done\n", h->frames);
  return 1;
}
