// vm_ops_exit.c - the script's ops that leave the room: another one, a menu, a fight.
#include "field_ops.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "move_priv.h"

// C0/4B2C -- op 0x88's colour-effect slot allocator. Walks $0520 in steps of 12 up to $60, so eight
// twelve-byte slots; a slot is free when its first byte is zero. Returns the byte offset (the ROM leaves it
// in Y, carry clear) or -1 when the table is full (carry set).
int ctVmOp88Alloc(const uint8_t* r) {
  for (int y = 0; y < 0x60; y += 12)                     // 4B38 ADC #000C / 4B3E CPY #0060
    if (r[BR_OBJSLOT_REC + y] == 0) return y;                    // 4B2F LDA $0520,Y / 4B32 BEQ ->4B45
  return -1;                                             // 4B47 SEC
}

// Op 0xE0 = C0/3AB7, the fade variant of ChangeLocation: one body for the graded runner and ct_vm.c's step() (F11).
void CtVmChangeLocFade(uint8_t* r, const uint8_t* script, int ip, CtHRet* out) {
  CtHRet h;
  // C0/3AB7: stage a location change, fade variant. Both exits are TYX / CLC with Y untouched, so the object
  // parks on the op; the commit happens elsewhere and replaces the script, and a re-entry meanwhile hits the
  // bit-7 guard.
  if (r[FR_TRANSFER_REQ] & 0x80) {                                       // 3AB9 BMI ->3AEE
    h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return;         // 3AEE TYX / CLC
  }
  int w1 = script[((ip + 1) & 0xFFFF)] | (script[((ip + 2) & 0xFFFF)] << 8);  // 3ABF
  PUT16(r, TMP_DEST_OPERAND, w1);                               // 3AC3 STA $D9 (16-bit)
  int loc = w1 & 0x01FF;                                        // 3AC5 AND #01FF -- nine bits
  r[FR_DEST_LOCATION] = (uint8_t)loc; r[FR_DEST_LOCATION + 1] = (uint8_t)(loc >> 8);    // 3AC8 STA $12 (16-bit)
  int w2 = script[((ip + 3) & 0xFFFF)] | (script[((ip + 4) & 0xFFFF)] << 8);  // 3ACC
  r[FR_DEST_TILE_X] = (uint8_t)w2; r[FR_DEST_TILE_Y] = (uint8_t)(w2 >> 8);      // 3AD0 STA $14 (16-bit)
  // $0116 is built from the first operand's high byte: the shifted middle nibble is stored, then bit 7 is ORed
  // in with TSB.
  int hb = r[TMP_DEST_OPERAND + 1];                             // 3AD4 LDA $DA
  r[FR_DEST_FACING] = (uint8_t)((hb >> 1) & 0x0F);                      // 3AD6/3AD7/3AD9
  r[FR_DEST_FACING] = (uint8_t)(r[FR_DEST_FACING] | (hb & 0x80));               // 3ADF TSB $16
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x80);                      // 3AE5 -- the one-shot latch
  r[FR_INIDISP_SHADOW] = 0x0F;                                             // 3AE9 STA $19
  h.ip = ip; h.carry = 0; h.ok = 1; *out = h;                   // 3AEB TYX / CLC -- no advance
}

// Op 0xE2, ROM C0/3B9E: stage a location change from four locals (op 0xE0's fade variant, C0/3AB7: the $0117 latch,
// the $0119 counter, the park). The location is the local's whole word, the facing byte as it is. Shared with the
// live VM (ct_vm.c step()); `script` = the $7F:2001 base. field_op_e0_fadechange.md.
void CtVmChangeLocVars(uint8_t* r, const uint8_t* script, int ip, CtHRet* out) {
  out->ip = ip; out->carry = 0; out->ok = 1;                         // both exits: X = the entry IP, CLC
  if (r[FR_TRANSFER_REQ] & 0x80) return;                                      // 3BA0 BMI ->3C02
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);           // 3BA2 STY $C7 (16-bit)
  int x1 = script[(ip + 1) & 0xFFFF] * 2, x2 = script[(ip + 2) & 0xFFFF] * 2;
  int x3 = script[(ip + 3) & 0xFFFF] * 2, x4 = script[(ip + 4) & 0xFFFF] * 2;
  r[FR_DEST_LOCATION] = r[FV_LOCAL_VARS + x1]; r[FR_DEST_LOCATION + 1] = r[FV_LOCAL_VARS + x1 + 1];      // 3BB1 LDA $7F0200,X / STA $12 (16-bit)
  r[FR_DEST_TILE_X] = r[FV_LOCAL_VARS + x2];                                       // 3BC4 / 3BC8
  r[FR_DEST_TILE_Y] = r[FV_LOCAL_VARS + x3];                                       // 3BD9 / 3BDD
  r[FR_DEST_FACING] = r[FV_LOCAL_VARS + x4];                                       // 3BEE / 3BF2
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x80);                           // 3BF4-3BF8
  r[FR_INIDISP_SHADOW] = 0x0F;                                                  // 3BFA-3BFC
}

// 0xC8 (C0/3757) -- the menu request, a rendezvous on $0117 / $0118 bit 6 (the shape of op 0x04's call-and-wait):
// outstanding -> park (375B -> 377D TYX / CLC); answered -> clear the ack and step over the operand (3774 TRB $18, SEC);
// neither -> publish the operand in $0125, TSB $17 / TRB $18 with A = $40, park (CLC). The main loop's dispatch C0/0CC7
// turns $0125 into a menu mode (C0/0CF2) and the menu's return sets the ack (C0/0D33-0D39, C0/19EB-19F7). One body for
// the graded runner and the live VM (F11). menu_shell_timing.md, menu2_form_screen.md.
int CtVmMenuReqFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  (void)rom; (void)romLen; (void)idx;
  if (script[ip] != FOP_OPEN_MENU) return 0;
  out->ok = 1;
  if (r[FR_TRANSFER_REQ] & 0x40) { out->ip = ip; out->carry = 0; return 1; }  // 375B / 377D TYX / CLC
  if (r[FR_ACK_FADE_FLAGS] & 0x40) {
    r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] & ~0x40);                         // 3774 LDA #40 / 3776 TRB $18
    out->ip = (ip + 2) & 0xFFFF; out->carry = 1; return 1;            // 3778 TYX / INX / INX / SEC
  }
  r[FV_MENU_OP_OPERAND] = script[(ip + 1) & 0xFFFF];                              // 3765 / 3769 STA $25
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x40);                            // 376D TSB $17
  r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] & ~0x40);                           // 376F TRB $18 -- A is still $40
  out->ip = ip; out->carry = 0; return 1;                             // 3771 TYX / CLC
}

// 0xDD / 0xDE (C0/3B1B; C0/3B45 = `LDA #01 / STA $1E / BRA ->3B1B`) -- the unconditional location change: stage the
// masked location word at $0100, the tile pair at $0102 and the arrival flags at $0104 (the reboot, C0/0066 `LDX $0100`,
// reads them). Five bytes, no latch, no fade, SEC. 0xDF and 0xE1 (the LDA $4210 / BPL spin, then 3B91 LDX #06FF / TXS /
// BRL ->0000) are not here. One body for the graded runner and the live VM (F11). field_op_e0_fadechange.md.
int CtVmChangeLocNow(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  (void)rom; (void)romLen; (void)idx;
  if (op != FOP_SET_LOCATION && op != FOP_SET_LOCATION_NO_RAMP) return 0;
  if (op == FOP_SET_LOCATION_NO_RAMP) r[MR_FIELD_LOAD_RAMP_SKIP] = 0x01;               // 3B45 LDA #01 / 3B47 STA $1E
  int w1 = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);   // 3B1F
  PUT16(r, TMP_DEST_OPERAND, w1);                                     // 3B23 STA $D9 (16-bit)
  int loc = w1 & 0x01FF;                                              // 3B25 AND #01FF -- nine bits
  r[MR_FIELD_LOCATION] = (uint8_t)loc; r[MR_FIELD_LOCATION + 1] = (uint8_t)(loc >> 8);          // 3B28 STA $00 (16-bit)
  int w2 = script[(ip + 3) & 0xFFFF] | (script[(ip + 4) & 0xFFFF] << 8);   // 3B2C
  r[MR_FIELD_LEAD_TILE_X] = (uint8_t)w2; r[MR_FIELD_LEAD_TILE_Y] = (uint8_t)(w2 >> 8);            // 3B30 STA $02 (16-bit)
  int hb = r[TMP_DEST_OPERAND + 1];                                   // 3B34 LDA $DA
  r[MR_FIELD_LEAD_FACING] = (uint8_t)((hb >> 1) & 0x0F);                            // 3B36 LSR / 3B37 AND #0F
  r[MR_FIELD_LEAD_FACING] = (uint8_t)(r[MR_FIELD_LEAD_FACING] | (hb & 0x80));                     // 3B3F TSB $04
  out->ip = (ip + 5) & 0xFFFF; out->carry = 1; out->ok = 1;           // 3B41 INX / INX / 3B43 SEC
  return 1;
}

// 0xD8 (C0/3A83) -- the battle request, a rendezvous on $0117 / $0118 bit 0. Three bytes, always CLC: a request in
// flight parks (3A87 -> 3AAA); the ack (raised at C0/18BF / 18D4) is consumed (3AAF TRB $18) and the IP steps over the
// op (3AB1-3AB5); otherwise 3A8F issues -- the two operands into $2989 / $2A1F, ORA #21 into $0117 (bit 0 battle, bit 5
// intro), STZ $011F -- and parks. One body for the graded runner and the live VM (F11). events.md.
int CtVmBattleReqFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  (void)rom; (void)romLen; (void)idx;
  if (script[ip] != FOP_START_BATTLE) return 0;
  out->ip = ip; out->carry = 0; out->ok = 1;                          // every exit is TYX(-ish) / CLC
  if (r[FR_TRANSFER_REQ] & 0x01) return 1;                                     // 3A87 -> 3AAA: pending, park
  if (r[FR_ACK_FADE_FLAGS] & 0x01) {                                             // 3A8D -> 3AAD: the ack
    r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] & (uint8_t)~0x01);                // 3AAF TRB $18
    out->ip = (ip + 3) & 0xFFFF; return 1;                            // 3AB1-3AB5 INX x3
  }
  r[BR_BATTLE_FLAGS] = script[(ip + 1) & 0xFFFF];                              // 3A91 / 3A95
  r[BR_BATTLE_FLAGS_2] = script[(ip + 2) & 0xFFFF];                              // 3A9A / 3A9E
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x21);                            // 3AA4 ORA #21
  r[FR_PLAYER_CONTROL] = 0x00;                                                   // 3AA8 STZ $1F
  return 1;                                                           // falls into 3AAA: park
}
