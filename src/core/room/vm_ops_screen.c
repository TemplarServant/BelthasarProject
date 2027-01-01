// vm_ops_screen.c - the script's ops on the picture: the text box, colours, fades, effects, the scroll, the screen's
// mode.
#include "rom_tables.h"
#include "field_ops.h"
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include "bank7f_ram.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "lz.h"          // ct_lz_decompress = the ported JSL C3/0002 the object loader calls
#include "move_priv.h"

// Ops 0xBB / 0xC1 / 0xC2 and 0xC0 / 0xC3 / 0xC4 -- the text box and the decision box: request, park, complete. One body
// for the graded runner and ct_vm.c's step() (F11); the live VM mirrors its host fields (the box's string, the decision's
// option lines) from what the body did. `idx` is X (the object's index, $016D). textbox.md,
// field_doors_occluders_decisionbox.md.
int CtVmTextFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  (void)rom; (void)romLen;
  CtHRet h;
  if (op == FOP_TEXTBOX_AUTO || op == FOP_TEXTBOX_TOP || op == FOP_TEXTBOX_BOTTOM) {
    // C0/3570 (op 0xBB) and its two siblings C0/35B5 (0xC1) / C0/35FC (0xC2) are one routine with a single hardwired
    // difference: STZ $30 (359E, two bytes) becomes LDA #01 / STA $30 (35E3) or LDA #02 / STA $30 (362A), and every branch
    // displacement around it shifts by 2. All three BRLs reach the same panic handler C0/2E1E. So $0130 is a
    // three-valued selector, 0/1/2.
    int pos = op == FOP_TEXTBOX_AUTO ? 0 : op == FOP_TEXTBOX_TOP ? 1 : 2;
    // C0/3570: four arms, only one consumes the op's two bytes. Arm 1: $012D == 0 falls into 3574 LDX #$7FE0 / 3577 BRL
    // C0/2E1E, a fatal-error hang; the port traps (ok = 0).
    if (r[FV_STRING_TABLE_PTR + 2] == 0) { h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1; }
    // 357C: a request is already in flight -- park on the opcode and yield, changing nothing.
    if (r[MR_FIELD_TEXTBOX_STATE] != 0) { h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return 1; }   // 35B2 TYX / 35B3 CLC
    // 3584: our request has completed (the per-object flag is set): clear it and advance. The only arm that advances.
    if (r[FV_OBJ_TEXTBOX_LATCH + idx] != 0) {
      r[FV_OBJ_TEXTBOX_LATCH + idx] = 0x00;                          // 35A7 LDA #00 / 35A9 STA $7F0A00,X
      h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; *out = h; return 1;   // 35AD TYX/INX/INX + 35B0 SEC
    }
    // 3586: issue the request, then park and yield until it completes.
    r[FV_OBJ_TEXTBOX_LATCH + idx] = 0x01;                            // 3586/3588
    r[FR_TEXTBOX_STRING_ID] = script[(ip + 1) & 0xFFFF];              // 358C-358E operand / 3592 STA $2A
    r[FR_TEXTBOX_SPEAKER_OBJ] = (uint8_t)idx;                           // 3594/3596 LDA $6D -- 8-bit, so the low byte only
    // ($32 keeps its number: the ROM proves no single meaning for it.)
    r[0x0132] = 0x00;                                   // 3598 STZ $32
    r[MR_FIELD_TEXTBOX_STATE] = 0x01;                                   // 359A/359C STA $29 -- the in-flight latch
    r[FR_TEXTBOX_POS_REQ] = (uint8_t)pos;                           // 359E STZ $30 (0xBB) | 35E3/362A LDA #imm / STA $30
    // 35A0 LDA #20 / 35A2 TRB $54 clears bit 5 of $0154 and leaves the other bits.
    r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & (uint8_t)~0x20);
    h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return 1;   // 35A4 TYX / 35A5 CLC -- park on the op
  }
  if (op != FOP_CHOICE_AUTO && op != FOP_CHOICE_TOP && op != FOP_CHOICE_BOTTOM) return 0;
  // C0/3643 / 36AA / 36DD: the decision-box request and wait: four arms over one issue tail at C0/3674; the three differ
  // only in the value put in $0130 (0, 1 or 2). Three bytes.
  if (r[FV_STRING_TABLE_PTR + 2] == 0) {                                  // 3643 / 3645 BNE -- non-zero continues
    // 3647 LDX #$7FE0 / 364A BRL C0/2E1E: the fatal hang (as above). The port traps.
    h.ip = ip; h.carry = 0; h.ok = 0; *out = h; return 1;
  }
  if (r[MR_FIELD_TEXTBOX_STATE] != 0) {                                  // 364D / 364F -- a request in flight
    h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return 1;   // 3671 TYX / CLC -- no writes
  }
  // 3651 LDX $6D is 16-bit, so this index takes $016E as its high byte (5A9C's STX $6D wrote the low byte only; 3699's
  // LDA $6D takes the low byte only).
  int x6 = (idx & 0xFF) | (r[FR_CURRENT_OBJECT + 1] << 8);
  int a0 = B7_IMAGE((FV_OBJ_TEXTBOX_LATCH - BANK_BYTES + x6) & 0xFFFF);
  if (r[a0] != 0) {                                      // 3653 / 3657 BNE -- ours completed
    r[a0] = 0x00;                                        // 365D / 365F
    r[B7_IMAGE((FV_OBJ_RESULT - BANK_BYTES + x6) & 0xFFFF)] = r[FV_DECISION_RESULT_LINE];   // 3663 LDA $66 / 3665 -- 8-bit both
    r[FR_DECISION_STATE] = 0x00;                                    // 3669 STZ $62
    h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; *out = h; return 1;   // 366B TYX / three INX / SEC
  }
  // Arm D: arm the request, then park. Both operands are read without moving the IP (36A7 TYX restores ip); only the
  // completion arm consumes the bytes.
  r[FR_TEXTBOX_POS_REQ] = (uint8_t)(op == FOP_CHOICE_AUTO ? 0x00 : op == FOP_CHOICE_TOP ? 0x01 : 0x02);  // 3659/36C0/36F3
  r[a0] = 0x01;                                          // 3674 / 3676
  r[FR_TEXTBOX_STRING_ID] = script[(ip + 1) & 0xFFFF];                 // 367C / 3680
  int o2 = script[(ip + 2) & 0xFFFF];                    // 3683
  r[TMP_DECISION_LINES] = (uint8_t)o2;                   // 3687 STA $D9 -- the whole byte
  r[FV_DECISION_LAST_LINE] = (uint8_t)(o2 & 0x03);                      // 3689 AND #03 / 368B
  r[FR_DECISION_FIRST_LINE] = (uint8_t)((o2 >> 2) & 0x03);               // 368D LDA $D9 / LSR / LSR / 3691 / 3693
  r[FR_DECISION_STATE] = 0x01;                                      // 3695 / 3697 -- the pair of 3669's 0
  r[FR_TEXTBOX_SPEAKER_OBJ] = (uint8_t)idx;                              // 3699 LDA $6D -- 8-bit, low byte only
  // ($32 keeps its number: the ROM proves no single meaning for it.)
  r[0x0132] = 0x00;                                      // 369D STZ $32
  r[MR_FIELD_TEXTBOX_STATE] = 0x01;                                      // 369F / 36A1 -- arms arm B next frame
  // 36A5 TRB $54 clears bit 5 (ops 0x2A/0x2B/0x32 set bits of the same byte with TSB).
  r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & (uint8_t)~0x20);
  h.ip = ip; h.carry = 0; h.ok = 1; *out = h; return 1;   // 36A7 TYX / CLC -- IP unchanged
}

// Op 0x2E, ROM C0/4A4E: one op, three jobs selected by the high nibble of operand 1: $40/$50 claim a colour-effect
// record (a $0520 slot through C0/4B2C, for the fades FD/E82C / FD/E5A4), $80 copies an inline palette blob twice,
// anything else is a two-byte no-op; the three arms have different lengths. Shared with the live VM (ct_vm.c
// step() and init pass). `script` is the $7F:2001 base; the carry comes back in `out` (CLC = the table was full).
void CtVmColorSlotOp(uint8_t* r, const uint8_t* script, int ip, CtHRet* out) {
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);      // 4A4E STY $C7 (16-bit)
  int o1 = script[(ip + 1) & 0xFFFF];                    // 4A52
  r[TMP_COLOR_EFFECT] = (uint8_t)o1;                            // 4A56 STA $D9
  int hi = o1 & 0xF0;                                           // 4A58
  if (hi == 0x40 || hi == 0x50) {                               // 4A5A / 4A61 -- both to 4A72
    int y = ctVmOp88Alloc(r);                                   // 4A72 JSR C0/4B2C
    // A full table still consumes the six bytes; only the carry differs, so the visit yields.
    if (y < 0) { out->ip = (ip + 6) & 0xFFFF; out->carry = 0; out->ok = 1; return; }   // 4A77 x6 / CLC
    r[BR_OBJSLOT_REC + y] = (uint8_t)(o1 & 0xF0);                       // 4A85
    r[BR_OBJSLOT_REC + 6 + y] = (uint8_t)(o1 & 0x0F);                       // 4A8C
    r[BR_OBJSLOT_REC + 1 + y] = script[(ip + 2) & 0xFFFF];           // 4A97
    r[BR_OBJSLOT_REC + 2 + y] = script[(ip + 3) & 0xFFFF];           // 4A9F
    int dd = script[(ip + 4) & 0xFFFF];                  // 4AA3
    r[TMP_COLOR_NIBBLES] = (uint8_t)dd;                         // 4AA7 STA $DD -- 8-bit here
    r[BR_OBJSLOT_REC + 5 + y] = script[(ip + 5) & 0xFFFF];           // 4AAE
    r[BR_OBJSLOT_REC + 4 + y] = 0x00;                                       // 4AB3
    r[BR_OBJSLOT_REC + 3 + y] = 0x08;                                       // 4AB8
    // The last two fields each replicate one nibble into both halves of the byte.
    r[TMP_COLOR_NIBBLE] = (uint8_t)((dd & 0xF0) >> 4);          // 4AC0 x4 LSR / 4AC4 STA $D9
    r[BR_OBJSLOT_REC + 7 + y] = (uint8_t)((dd & 0xF0) | ((dd & 0xF0) >> 4));    // 4ACC
    r[TMP_COLOR_NIBBLE] = (uint8_t)((dd & 0x0F) << 4);          // 4AD3 x4 ASL / 4AD7 STA $D9
    r[BR_OBJSLOT_REC + 8 + y] = (uint8_t)((dd & 0x0F) | ((dd & 0x0F) << 4));    // 4ADF
    out->ip = (ip + 6) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 4AE2 SEC
  }
  if (hi != 0x80) {                                             // 4A68
    out->ip = (ip + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 4A6F INX / SEC
  }
  // 4AE4: copy an inline blob twice. The operands are a table index and a 16-bit length, then the payload, so the
  // IP advance depends on the script.
  int o2 = script[(ip + 2) & 0xFFFF];                    // 4AE8
  int ddw = (o2 * 2) & 0xFFFF;                                  // 4AF1 ASL A (16-bit)
  PUT16(r, TMP_COLOR_DEST, ddw);                                // 4AF2 STA $DD -- 16-bit,
                                                                // unlike the same store above
  // REP #20 from 4AEC is still in force, so 4AFA reads two bytes.
  int word = script[(ip + 3) & 0xFFFF] | (script[(ip + 4) & 0xFFFF] << 8);
  int cnt = (word - 3) & 0xFFFF;                                // 4AFE x3 DEC A
  PUT16(r, TMP_RUN_LAST_BYTE, cnt);                           // 4B01 STA $C1 (16-bit)
  int src = (ip + 5 + 0x2001) & 0xFFFF;                         // 4B05/4B06 TXA / ADC #2001
  PUT16(r, TMP_COLOR_SOURCE, src);                              // 4B0A STA $DB (16-bit)
  // `54 7E 7F` MVN: destination bank first, so it reads bank $7F (the script) and writes $7E. It moves A+1 bytes,
  // A being the length less three. The second move re-reads the same source from $DB and lands $200 lower.
  for (int pass = 0; pass < 2; pass++) {
    int dstv = ((pass ? 0x2000 : 0x2200) + ddw) & 0xFFFF;       // 4AF5 / 4B16
    for (int k = 0; k <= cnt; k++)
      r[(dstv + k) & 0xFFFF] = script[(ip + 5 + k) & 0xFFFF];   // = $7F:(src + k), src = ip + 5 + $2001
  }
  // 4B22 TXA / SBC #2001 -- X ends past the payload, so this lands on ip + word + 3.
  out->ip = (ip + word + 3) & 0xFFFF; out->carry = 1; out->ok = 1; return;
}

// C0/4892: op 0x88, the per-object colour/palette effect, shared with the live VM (ct_vm.c). `idx` = obj*2; always
// handles the op. Arms by operand: 48C0 restore, 4919 (4 bytes), 4970 (5 bytes), 49F8 (palette upload), else 48BD
// (ip+2, SEC). 4892 STY $C7 spills the op's own IP; the slots are C0/4B2C's. field_op88_objslot.md.
void CtVmColorFx(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)ip; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(ip >> 8);      // 4892 STY $C7 (16-bit)
  int sel = script[(ip + 1) & 0xFFFF];                   // 4896
  if (sel != 0) r[TMP_COLOR_EFFECT] = (uint8_t)sel;             // 489C -- not on the zero arm
  int pal = r[FV_OBJ_PALETTE + idx];
  if (sel == 0) {
    // 48C0 restore.
    int slot = r[FV_OBJ_PAL_ROTATE_REF + idx] | (r[FV_OBJ_PAL_ROTATE_REF + 1 + idx] << 8);      // 48C4, 16-bit
    if (slot & 0x8000) {                                        // 48C8 BMI -- nothing active
      out->ip = (ip + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;   // 4911
    }
    r[FV_OBJ_PAL_ROTATE_REF + idx] = 0xFF; r[FV_OBJ_PAL_ROTATE_REF + 1 + idx] = 0xFF;           // 48CB/48CE
    r[BR_OBJSLOT_REC + slot] = 0x00;                                    // 48D6 -- release the slot
    // 48DE-48ED: dest = $7E:($2102 + pal*16). 48F0 `LDA $1400,X` is the 16-bit ROM offset the
    // object loader stashed there; the source bank is $E4 (MVN is `54 dd ss`, dest first).
    int dst = (BR_CGRAM_BASE + 0x102 + pal * 16) & 0xFFFF;
    int src = r[FV_OBJ_PAL_OFFSET + idx] | (r[FV_OBJ_PAL_OFFSET + 1 + idx] << 8);
    for (int k = 0; k < 0x18; k++) {                            // 48F5 LDA #0017 -> 24 bytes
      int s = ROM_BANK_E4 + ((src + k) & 0xFFFF);
      r[(dst + k) & 0xFFFF] = (s < romLen) ? MR(s) : 0;        // 48F8 MVN $7E,$E4
    }
    for (int k = 0; k < 0x18; k++) {                            // 4902/4905 -- the same source
      int s = 0x240000 + ((src + k) & 0xFFFF);                  //   again, dest + $200
      r[(dst + CGRAM_LIVE_AFTER_BASE + k) & 0xFFFF] = (s < romLen) ? MR(s) : 0;
    }
    out->ip = (ip + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 490B
  }
  if (sel == 0x20 || sel == 0x30) {
    // 4919: a four-byte effect. The selectors are compared whole (489E, 48A2) before 48A6 AND #F0, so $21 is not
    // $20 here.
    int y = ctVmOp88Alloc(r);                                   // 4919 JSR C0/4B2C
    if (y < 0) { out->ip = (ip + 4) & 0xFFFF; out->carry = 0; out->ok = 1; return; }   // 491E, CLC
    r[FV_OBJ_PAL_ROTATE_REF + idx] = (uint8_t)y; r[FV_OBJ_PAL_ROTATE_REF + 1 + idx] = (uint8_t)(y >> 8);     // 492B, 16-bit
    r[BR_OBJSLOT_REC + y] = (uint8_t)sel;                               // 4933
    int db = ((pal << 3) + 0x80) & 0xFF;                        // 493B-4941 STA $DB
    r[TMP_COLOR_PALETTE] = (uint8_t)db;
    int o2 = script[(ip + 2) & 0xFFFF];  r[TMP_COLOR_RANGE] = (uint8_t)o2;   // 4947/494B
    r[BR_OBJSLOT_REC + 5 + y] = script[(ip + 3) & 0xFFFF];           // 4952
    r[BR_OBJSLOT_REC + 4 + y] = 0x00;                                       // 4957
    r[BR_OBJSLOT_REC + 2 + y] = (uint8_t)(o2 & 0x0F);                       // 495F
    r[BR_OBJSLOT_REC + 1 + y] = (uint8_t)(((o2 >> 4) + db) & 0xFF);         // 496B
    out->ip = (ip + 4) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 496E
  }
  if ((sel & 0xF0) == 0x40 || (sel & 0xF0) == 0x50) {
    // 4970: a five-byte effect, selected on the masked nibble.
    int y = ctVmOp88Alloc(r);                                   // 4970 JSR C0/4B2C
    if (y < 0) { out->ip = (ip + 5) & 0xFFFF; out->carry = 0; out->ok = 1; return; }   // 4975, CLC
    r[BR_OBJSLOT_REC + y] = (uint8_t)(sel & 0xF0);                      // 4982
    r[BR_OBJSLOT_REC + 6 + y] = (uint8_t)(sel & 0x0F);                      // 4989
    int db = ((pal << 3) + 0x80) & 0xFF;                        // 4991-4997
    r[TMP_COLOR_PALETTE] = (uint8_t)db;
    int o2 = script[(ip + 2) & 0xFFFF];  r[TMP_COLOR_RANGE] = (uint8_t)o2;   // 499D/49A1
    int o3 = script[(ip + 3) & 0xFFFF];  r[TMP_COLOR_NIBBLES] = (uint8_t)o3;   // 49A4/49A8
    r[BR_OBJSLOT_REC + 5 + y] = script[(ip + 4) & 0xFFFF];           // 49AF
    r[BR_OBJSLOT_REC + 4 + y] = 0x00;                                       // 49B4
    r[BR_OBJSLOT_REC + 3 + y] = 0x08;                                       // 49B9
    r[BR_OBJSLOT_REC + 2 + y] = (uint8_t)(o2 & 0x0F);                       // 49C1
    r[BR_OBJSLOT_REC + 1 + y] = (uint8_t)(((o2 >> 4) + db) & 0xFF);         // 49CD
    // 49D0-49F3: each nibble of operand 3 is replicated into both halves of its own byte.
    r[TMP_COLOR_NIBBLE] = (uint8_t)((o3 & 0xF0) >> 4);          // 49D8
    r[BR_OBJSLOT_REC + 7 + y] = (uint8_t)((o3 & 0xF0) | ((o3 & 0xF0) >> 4));// 49E0
    r[TMP_COLOR_NIBBLE] = (uint8_t)((o3 & 0x0F) << 4);          // 49EB
    r[BR_OBJSLOT_REC + 8 + y] = (uint8_t)((o3 & 0x0F) | ((o3 & 0x0F) << 4));// 49F3
    out->ip = (ip + 5) & 0xFFFF; out->carry = 1; out->ok = 1; return;     // 49F6
  }
  if ((sel & 0xF0) == 0x80) {
    // 49F8: a direct palette upload, the only variable-length op in this file. 4A1C LDA $7F2001,X is 16-bit
    // (REP #20 from 4A0B), so the count is a word at ip+2, and three DEC A make MVN move count-2 bytes. The exit
    // rebuilds the IP from X (4A46 SBC #2001): ip + count + 2.
    int db = ((pal << 3) + 0x80) & 0xFF;                        // 49FD-4A03
    r[TMP_COLOR_PALETTE] = (uint8_t)db;
    int dd = (((sel & 0x0F) | db) * 2) & 0xFFFF;                // 4A05-4A11 STA $DD (16-bit)
    PUT16(r, TMP_COLOR_DEST, dd);
    int cnt = script[(ip + 2) & 0xFFFF] |
              (script[(ip + 3) & 0xFFFF] << 8);          // 4A1C, 16-bit
    int n = (cnt - 3) & 0xFFFF;                                 // 4A20-4A22 DEC A x3
    PUT16(r, TMP_RUN_LAST_BYTE, n);                           // 4A23 STA $C1 (16-bit)
    int sadr = (ip + 4 + 0x2001) & 0xFFFF;                      // 4A27-4A2C STA $DB (16-bit)
    PUT16(r, TMP_COLOR_SOURCE, sadr);
    for (int k = 0; k <= n; k++)                                // 4A32 MVN $7E,$7F
      r[(BR_CGRAM_LIVE + dd + k) & 0xFFFF] = script[(ip + 4 + k) & 0xFFFF];   // = $7F:(sadr + k)
    for (int k = 0; k <= n; k++)                                // 4A40, dest $2000, same source
      r[(BR_CGRAM_BASE + dd + k) & 0xFFFF] = script[(ip + 4 + k) & 0xFFFF];
    out->ip = (ip + cnt + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;
  }
  out->ip = (ip + 2) & 0xFFFF; out->carry = 1; out->ok = 1; return;       // 48BD -- the default arm
}

// C0/3FAF: op 0xFF, the screen mode. 3FB1 reads the sub, 3FB5 `STA $DF` stores it before anything else, 3FB7 `CMP #90 /
// BCS ->4000` splits it. The < $90 half (3FBB-3FFC) ramps $19 to black, quiesces (C0/0B4E), resets the stack and JMLs
// out of the field engine (C3:0000 below $80, else FD:FFF1/FFEB/FFE8/FFE5): `hk->leave` is the host's, and the visit
// parks on the op. The >= $90 half is the 20-entry table C0/400E (`4009 JSR ($400E,X) / 400C CLC`): 96 (C0/4181, the
// vblank spin and JML FD/C000) is `hk->reboot`'s, parked; 9F (C0/3E7C) is the C2 gate's leaf 8; A0-A3 are the stub
// $5F6E and past A3 the index runs into code -- not ported. With no hook (the graded runner, the sweep) those trap
// (ok = 0, the IP on the op). Shared by CtFieldRunnerOne and ct_vm.c step(). live_vm_op_gaps.md "The screen mode".
int CtVmScreenModeFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx,
                         const CtVmScreenModeHooks* hk, CtHRet* out) {
  (void)idx;
  if (script[ip & 0xFFFF] != FOP_SCREEN_MODE) return 0;
  int sc = script[(ip + 1) & 0xFFFF];                   // 3FAF TYX / INX / 3FB1 LDA $7F2001,X
  r[FV_SCREEN_MODE_SUB] = (uint8_t)sc;                  // 3FB5 STA $DF -- before the CMP
  out->ip = ip; out->carry = 0; out->ok = 0;
  if (sc < FOP_SCREEN_MODE_IRIS_OPEN) {                 // 3FB9 BCS not taken: the field engine is left
    if (hk && hk->leave) { hk->leave(hk->ctx, sc); out->ok = 1; }
    return 1;
  }
  if (sc == FOP_SCREEN_MODE_REBOOT) {                   // C0/4181
    if (hk && hk->reboot) { hk->reboot(hk->ctx); out->ok = 1; }
    return 1;
  }
  if (sc > FOP_SCREEN_MODE_TITLE_FLAG) return 1;        // table entries 16-19 ($5F6E) and beyond: not ported
  if (sc == FOP_SCREEN_MODE_TITLE_FLAG) {
    // C0/3E7C `INY / INY / STY $C7 / LDA #08 / BRA ->3E67`, 3E67 `JSL C2:8004 / LDX $C7 / RTS`. X at the JSL is
    // 4008's `TAX` of (9F - 90) * 2 = $1E (3E7C loads none); Y = ip + 2. Leaf 8 (C2/8D63) is `LDA #FF / STA $30:7FE2 /
    // RTS`: the title screen's fourth-option flag (menu2_save_rest.md) goes to FF, in the cart's SRAM, which this body
    // does not hold -- `hk->sram`. The gate's epilogue runs as for every leaf.
    int spill = (ip + 2) & 0xFFFF;
    r[FV_SCRIPT_IP_SPILL] = (uint8_t)spill; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(spill >> 8);   // 3E7E STY $C7
    (void)ctVmC2Gate(r, rom, romLen, 8, spill, (sc - 0x90) * 2, NULL);
    if (hk && hk->sram) hk->sram(hk->ctx, 0x1FE2, 0xFF);                   // C2/8D65 STA $307FE2
    out->ip = spill; out->carry = 0; out->ok = 1;       // 3E6B LDX $C7 / RTS, 400C CLC
    return 1;
  }
    switch (sc) {
      case FOP_SCREEN_MODE_IRIS_OPEN: case FOP_SCREEN_MODE_CIRCLE_OPEN: {
        // C0/4036 and C0/4191: identical but for the mode they arm. Five bytes: three operands from ip+2..ip+4;
        // $013C is zeroed.
        r[FR_IRIS_CENTER_X] = r[FV_SCRIPT_IMAGE + 1 + ((ip + 2) & 0xFFFF)];         // 4039 / 4194
        r[FR_IRIS_CENTER_Y] = r[FV_SCRIPT_IMAGE + 1 + ((ip + 3) & 0xFFFF)];         // 4040 / 419B
        r[FR_IRIS_TARGET_RADIUS] = r[FV_SCRIPT_IMAGE + 1 + ((ip + 4) & 0xFFFF)];         // 4047 / 41A2
        r[FR_IRIS_RADIUS] = 0x00;                             // 404D / 41A8 STZ $3C
        r[FR_WINDOW_FX_STATE] = (uint8_t)(sc == FOP_SCREEN_MODE_IRIS_OPEN ? 0x01 : 0x04);  // 404F / 41AA -- the only difference
        out->ip = (ip + 5) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      }
      case FOP_SCREEN_MODE_IRIS_CLOSE:                        // C0/4055
        r[FR_WINDOW_FX_STATE] = 0x02;                                     // 4058 / 405A
        out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      case FOP_SCREEN_MODE_CIRCLE_CLOSE: case FOP_SCREEN_MODE_CIRCLE_FIXED_1: case FOP_SCREEN_MODE_CIRCLE_FIXED_2:
      case FOP_SCREEN_MODE_VORTEX: case FOP_SCREEN_MODE_WINDOW_OFF:
        // C0/41B0/41B4/41B8/41C0/41C4 -- five two-byte entries into one tail at C0/41BA
        // (`STA $39 / TYX / INX / INX`). $41B8 is the fall-through case and the other four BRA in.
        r[FR_WINDOW_FX_STATE] = (uint8_t)(sc == FOP_SCREEN_MODE_CIRCLE_CLOSE ? 0x05 : sc == FOP_SCREEN_MODE_CIRCLE_FIXED_1 ? 0x07 :
                              sc == FOP_SCREEN_MODE_CIRCLE_FIXED_2 ? 0x09 : sc == FOP_SCREEN_MODE_VORTEX ? 0x0B : 0x0E);
        out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      case FOP_SCREEN_MODE_PUSH_DONE:                         // C0/41DC
        // LDA #02 / TRB $54 clears bit 1 of $0154.
        r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & (uint8_t)~0x02);    // 41DE
        out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      case FOP_SCREEN_MODE_WARP_CIRCLE:                       // C0/41C8
        if (r[FR_WINDOW_FX_STATE] == 0x00) {                              // 41CA BEQ ->41D6
          r[FR_WINDOW_FX_STATE] = 0x0C;                                   // 41D6 / 41D8
          out->ip = ip; out->carry = 0; out->ok = 1; break;            // 41DA TYX -- parks
        }
        if (r[FR_WINDOW_FX_STATE] == 0x0D) {                              // 41CC CMP #0D / 41CE BEQ ->41D2
          out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;   // and $0139 is left at $0D
        }
        out->ip = ip; out->carry = 0; out->ok = 1; break;              // 41D0 -- still running, park
      default: {
        // C0/405D / 40EF / 40B3 / 4145 -- ops 0x92/0x93/0x94/0x95, one shape with two finish
        // bodies. Each is a three-state handshake against $0139 and $0350.
        int p = (sc == FOP_SCREEN_MODE_WIPE_OPEN_1 || sc == FOP_SCREEN_MODE_WIPE_CLOSE_1) ? 0x01 : 0x02;  // 4098 / 412A / 40D4 / 4166
        int c = (sc == FOP_SCREEN_MODE_WIPE_OPEN_1) ? 0x00 : (sc == FOP_SCREEN_MODE_WIPE_OPEN_2) ? 0x01 : (sc == FOP_SCREEN_MODE_WIPE_CLOSE_2) ? 0x02 : 0x03;
        int shortFinish = (sc == FOP_SCREEN_MODE_WIPE_CLOSE_1 || sc == FOP_SCREEN_MODE_WIPE_CLOSE_2);  // 40C2 / 4154 vs 406C / 40FE
        if (r[FR_WINDOW_FX_STATE] == 0x00) {                              // 405F BEQ ->408E
          if (r[FV_WIPE_MODE] != 0) { out->ip = ip; out->carry = 0; out->ok = 1; break; }   // 4091 -- busy, park
          r[FV_WIPE_STEP] = 0x00;                                   // 4095 STZ $0351
          r[FV_WIPE_MODE] = (uint8_t)p;                             // 409A
          r[FV_WIPE_TABLE_PTR] = 0xC8; r[FV_WIPE_TABLE_PTR + 1] = 0x17;                 // 40A0 STX $0352 -- 16-bit
          r[FV_WIPE_TABLE_PTR + 2] = 0x7F;                                   // 40A5 -- so $0352-4 = $7F:17C8
          r[FR_WINDOW_FX_STATE] = 0x03;                                   // 40AA
          r[FV_WIPE_EDGE] = (uint8_t)c;                       // 40AE
          out->ip = ip; out->carry = 0; out->ok = 1; break;            // 40B1 TYX -- parks until done
        }
        // 4061 CMP #03 / 4063 BNE: any mode other than 3 is somebody else's, so park.
        if (r[FR_WINDOW_FX_STATE] != 0x03 || r[FV_WIPE_MODE] != 0) {            // 4063 / 4068
          out->ip = ip; out->carry = 0; out->ok = 1; break;            // 406A TYX
        }
        if (shortFinish) {
          r[FR_INIDISP_SHADOW] = 0x00;                                   // 40C2 / 4154 STZ $19 -- brightness
          r[FR_WINDOW_FX_STATE] = 0x00;                                   // 40C4 / 4156 STZ $39
        } else {
          r[FR_WINDOW_FX_STATE] = 0x00;                                   // 406C / 40FE
          r[FV_TMW_SHADOW] = 0x00; r[FV_TSW_SHADOW] = 0x00;               // 4070 / 4074 (long, 8-bit each)
          r[FR_W12SEL_SHADOW] = 0x00; r[FR_W34SEL_SHADOW] = 0x00;                 // 407A / 407D
          r[FR_WOBJSEL_SHADOW] = 0x00; r[FR_WH3_SHADOW] = 0x00;                 // 4080 / 4083 -- $0BDC is skipped
          r[FR_HDMAEN_SHADOW] = (uint8_t)(r[FR_HDMAEN_SHADOW] & (uint8_t)~0x80);  // 4088 TRB $28 -- reset, not store
        }
        out->ip = (ip + 2) & 0xFFFF; out->carry = 0; out->ok = 1; break;
      }
    }
  return 1;
}
// The screen-effect ops: 0xF1 (C0/3D07, the colour-math transition) and 0xFE (C0/3F26, the eight interpolation
// channels C0/21E1's entry 6 runs). Shared with the live VM (ct_vm.c step()). `script` + `ip` as CtVmPokeFamily.
// Returns 1 if `script[ip]` is one of them (the IP and the carry in *out).
int CtVmScreenFxOp(uint8_t* r, const uint8_t* script, int ip, CtHRet* out) {
  CtHRet h = { ip, 1, 0 };
  switch (script[ip]) {
    case FOP_FADE_COLOR_MATH: {
      // C0/3D07: stage a colour-math transition. $0BDF shadows $2131 (CGADSUB): the operand's top three bits (#E0) and
      // low five (#1F). It only stages: $0118 |= 0x18, the main loop runs it (op 0xF3 waits on bit 3). A zero first
      // operand takes two bytes (3D0F's INX skipped), the other arms three. events.md.
      int o1 = script[((ip + 1) & 0xFFFF)];                    // 3D09
      if (o1 == 0) {                                                // 3D0D BEQ ->3D6B
        r[FV_COLDATA_TARGET] = 0xE0;                                           // 3D6D STA $22
        r[FR_COLDATA_SHADOW] = 0xE0;                                           // 3D6F STA $21
        r[FR_CGADSUB_SHADOW] = r[FR_MAP_CGADSUB];                                      // 3D71/3D74 restore the shadow
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;     // 3D77 INX / SEC -- two bytes
      }
      r[FV_COLDATA_TARGET] = (uint8_t)o1;                                      // 3D10 STA $22
      r[TMP_COLDATA_PLANES] = (uint8_t)(o1 & 0xE0);                 // 3D14 STA $D9
      r[FR_COLDATA_SHADOW] = (uint8_t)((r[FR_COLDATA_SHADOW] & 0x1F) | (o1 & 0xE0));      // 3D1C -- mode from the operand
      int o2 = script[((ip + 2) & 0xFFFF)];                    // 3D1E
      if (o2 == 0) {                                                // 3D22 BEQ ->3D44
        r[FR_COLDATA_SHADOW] = r[FV_COLDATA_TARGET];                                      // 3D46 -- full byte, not masked
        r[FR_CGADSUB_SHADOW] = 0x17;                                           // 3D4A
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;     // 3D4D INX / SEC
      }
      if (o2 & 0x80) {                                              // 3D24 BMI ->3D50
        int n = o2 & 0x7F;                                          // 3D50 AND #7F
        if (n == 0) {                                               // 3D52 BEQ ->3D5F
          r[FR_COLDATA_SHADOW] = r[FV_COLDATA_TARGET];                                    // 3D61
          r[FR_CGADSUB_SHADOW] = 0x97;                                         // 3D65
          h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;   // 3D68 INX / SEC
        }
        r[FV_COLDATA_FADE_RATE] = (uint8_t)n; r[FV_COLDATA_FADE_COUNTDOWN] = (uint8_t)n;             // 3D54 / 3D56
        r[FR_CGADSUB_SHADOW] = 0x97;                                           // 3D5A -- subtract
      } else {
        r[FV_COLDATA_FADE_RATE] = (uint8_t)o2; r[FV_COLDATA_FADE_COUNTDOWN] = (uint8_t)o2;           // 3D26 / 3D28
        r[FR_CGADSUB_SHADOW] = 0x17;                                           // 3D2C -- add
      }
      // 3D2F (fallthrough, and the BRA at 3D5D) recomputes $01D9/$0121 from $0122 = o1, so both stores rewrite the
      // values already there; kept because the ROM issues them.
      r[TMP_COLDATA_PLANES] = (uint8_t)(r[FV_COLDATA_TARGET] & 0xE0);          // 3D33 STA $D9
      r[FR_COLDATA_SHADOW] = (uint8_t)((r[FR_COLDATA_SHADOW] & 0x1F) | (r[FV_COLDATA_TARGET] & 0xE0));   // 3D3B STA $21
      r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] | 0x18);                      // 3D3F TSB $18 -- request it
      h.ip = (ip + 3) & 0xFFFF; h.carry = 0; h.ok = 1; break;       // 3D41 INX / CLC -- yields
    }
    case FOP_QUAD_WINDOW: {
      // C0/3F26: build eight interpolation channels. Eighteen bytes: a duration, then eight (start, target) pairs.
      // Each pair gets a per-frame delta in 8.8 fixed point through the hardware divider and a seeded running value;
      // $0139 = 6 then arms the effect dispatcher C0/21E1. Single exit, ip+18, CLC.
      int D = script[((ip + 1) & 0xFFFF)];           // 3F28
      r[TMP_QUAD_FRAMES] = (uint8_t)D;                    // 3F2C STA $F4 -- 8-bit, $01F5 untouched
      r[FV_QUAD_COUNTDOWN] = (uint8_t)D;                            // 3F2E STA $7F1CE8, the live countdown
      int c7 = (ip + 2) & 0xFFFF;
      r[FV_SCRIPT_IP_SPILL] = (uint8_t)c7; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(c7 >> 8);     // 3F33 STX $C7 (16-bit)
      r[TMP_QUAD_START] = 0x00;                           // 3F35 -- once, outside the loop, so the
                                                          // 16-bit word at $01F0 always reads a<<8
      r[TMP_QUAD_CHAN_OFFSET] = 0x00; r[TMP_QUAD_CHAN_OFFSET + 1] = 0x00;   // 3F37 / 3F39
      r[TMP_QUAD_CHANS_LEFT] = 0x08;                      // 3F3B -- the channel count is hardcoded
      for (int i = 0; i < 8; i++) {
        int a = script[(c7 & 0xFFFF)];               // 3F41
        r[TMP_QUAD_START + 1] = (uint8_t)a;               // 3F45 STA $F1
        int b = script[((c7 + 1) & 0xFFFF)];         // 3F48
        c7 = (c7 + 2) & 0xFFFF;
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)c7; r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)(c7 >> 8);   // 3F4D STX $C7
        int f0 = r[TMP_QUAD_START] | (r[TMP_QUAD_START + 1] << 8);   // 3F55 SBC $F0 reads the word = a<<8
        int diff = (((b << 8) & 0xFFFF) - f0) & 0xFFFF;   // 3F4F XBA / 3F50 LDA #00 / 3F54 SEC/SBC
        int q;
        if (diff == 0) {                                  // 3F57 BEQ ->3F91
          q = 0;                                          // the divider is not touched on this arm
        } else if (b > a) {                               // 3F59 BCS ->3F7B (carry = no borrow)
          q = ctSnesDiv16(diff, D);                       // 3F7B $4204 / 3F82 $4206 / 3F8E $4214
        } else {
          int mag = ((diff ^ 0xFFFF) + 1) & 0xFFFF;       // 3F5B EOR #FFFF / 3F5E INC A
          q = ((ctSnesDiv16(mag, D) ^ 0xFFFF) + 1) & 0xFFFF;       // 3F75 EOR #FFFF / 3F78 INC A
        }
        int xi = r[TMP_QUAD_CHAN_OFFSET] | (r[TMP_QUAD_CHAN_OFFSET + 1] << 8);   // 3F91 LDX $F6 (16-bit)
        r[FV_QUAD_CHAN_DELTA + xi]     = (uint8_t)q;                 // 3F93 STA $7F1CF9,X -- 16-bit on all
        r[FV_QUAD_CHAN_DELTA + xi + 1] = (uint8_t)(q >> 8);          //      three arms
        int cur = r[TMP_QUAD_START] | (r[TMP_QUAD_START + 1] << 8);   // 3F97 LDA $F0 (16-bit) = a<<8
        r[FV_QUAD_CHAN_VALUE + xi]     = (uint8_t)cur;               // 3F99 STA $7F1CE9,X (16-bit)
        r[FV_QUAD_CHAN_VALUE + xi + 1] = (uint8_t)(cur >> 8);
        xi = (xi + 2) & 0xFFFF;
        PUT16(r, TMP_QUAD_CHAN_OFFSET, xi);                        // 3F9F STX $F6 -- also $01F7
        r[TMP_QUAD_CHANS_LEFT] = (uint8_t)(r[TMP_QUAD_CHANS_LEFT] - 1);   // 3FA3 DEC $EE
      }
      r[FR_WINDOW_FX_STATE] = 0x06;                                   // 3FA7/3FA9 -- arms C0/21E1's dispatcher
      h.ip = (ip + 18) & 0xFFFF; h.carry = 0; h.ok = 1; break;     // 3FAB LDX $C7 / CLC
    }
    default: return 0;
  }
  *out = h;
  return 1;
}

// 0xF0 / 0xF2 / 0xF3 (C0/3CD0, 3CFD, 3D7A) -- the screen fade request (instant brightness or the timed arm C0/1F24 runs)
// and the two waits on $0118 (bit 1, the fade; bit 3, op 0xF1's colour-math fade). One body for the graded runner and
// the live VM (F11); ct_vm.c mirrors the brightness it keeps in C (vmFadeOp).
int CtVmFadeFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_FADE_BRIGHTNESS: {
        // C0/3CD0: screen fade / brightness. Two bytes, CLC, ip+2 on both arms: low nibble != 0 -> $011C = $011D = low,
        // $011B = high, and LDA #02 / TSB $18 (the wait op 0xF2 spins on); low == 0 -> $0119 = high (the brightness
        // byte). events.md.
        int v = script[((ip + 1) & 0xFFFF)];          // 3CD2
        r[TMP_FADE_OPERAND] = (uint8_t)v;                  // 3CD7 STA $D9
        int lo = v & 0x0F, hi = (v >> 4) & 0x0F;
        if (lo != 0) {
          r[FV_BRIGHT_FADE_RATE] = (uint8_t)lo;                         // 3CDD
          r[FV_BRIGHT_FADE_COUNTDOWN] = (uint8_t)lo;                         // 3CDF
          r[FV_BRIGHT_FADE_TARGET] = (uint8_t)hi;                         // 3CE9
          r[FR_ACK_FADE_FLAGS] = (uint8_t)(r[FR_ACK_FADE_FLAGS] | 0x02);         // 3CED TSB $18
        } else {
          r[FR_INIDISP_SHADOW] = (uint8_t)hi;                         // 3CF9
        }
        h.ip = (ip + 2) & 0xFFFF; h.carry = 0; h.ok = 1; break;
      }
      case FOP_WAIT_BRIGHTNESS_FADE:
        // C0/3CFD -- wait on $0118 bit 1, the bit op 0xF0's non-zero arm sets with `TSB $18`. One
        // byte, always CLC, park while set. Same shape as 0xF3, one bit over.
        h.ip = (r[FR_ACK_FADE_FLAGS] & 0x02) ? ip : ((ip + 1) & 0xFFFF);
        h.carry = 0; h.ok = 1; break;
      case FOP_WAIT_COLOR_MATH_FADE:
        // C0/3D7A: wait on $0118 bit 3. TYX / LDA $18 / BIT #08 / BNE ->3D82 / INX / CLC / RTS. One byte, CLC either
        // way: bit set parks on this byte, bit clear advances to ip+1.
        h.ip = (r[FR_ACK_FADE_FLAGS] & 0x08) ? ip : ((ip + 1) & 0xFFFF);
        h.carry = 0; h.ok = 1; break;
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0x5A / 0xB8 (C0/6A12, C0/3557) -- the two stage-a-byte ops: 0x5A stores its operand at $7F0000 (the storyline,
// `STA $7F0000`, unmasked); 0xB8 stores three at $012B/$012C/$012D (the text machine's string table; op 0xBB reads
// them). Both end SEC. One body for the graded runner and the live VM (F11).
int CtVmStageFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  (void)rom; (void)romLen; (void)idx;
  if (op == FOP_SET_STORY) {                                          // 6A12 INY / TYX / LDA $7F2001,X / STA $7F0000
    r[B7_IMAGE(B7_STORYLINE)] = script[(ip + 1) & 0xFFFF];
    out->ip = (ip + 2) & 0xFFFF;                                      // 6A1C INX
  } else if (op == FOP_SET_STRING_TABLE) {
    r[FV_STRING_TABLE_PTR] = script[(ip + 1) & 0xFFFF];                            // 3559 / 355D
    r[FV_STRING_TABLE_PTR + 1] = script[(ip + 2) & 0xFFFF];                            // 3560 / 3564
    r[FV_STRING_TABLE_PTR + 2] = script[(ip + 3) & 0xFFFF];                            // 3567 / 356B
    out->ip = (ip + 4) & 0xFFFF;                                      // 356D INX
  } else return 0;
  out->carry = 1; out->ok = 1;                                        // 6A1D / 356E SEC
  return 1;
}

// 0x33 (C0/3711) -- the script takes an OBJ palette slot and uploads its 24 bytes.
int CtVmPalOp33(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_SET_SELF_PALETTE: {
        // C0/3711: assign this object's palette slot, pal = (operand & 7) * 2 (371E ASL A / 371F AND #0E), into $0F81,X
        // and upload it by op 0x88's restore tail (48DE-490B). It opens with LDA #80 / TSB $54. Two bytes (371C STX $C7
        // spills ip+2), SEC. field_op88_objslot.md.
        r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] | 0x80);                       // 3711 LDA #80 / TSB $54
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)(ip + 2); r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)((ip + 2) >> 8);   // 371C (16-bit)
        int pal33 = (script[ip + 1] << 1) & 0x0E;    // 371E ASL / 371F AND #0E
        r[FV_OBJ_PALETTE + idx] = (uint8_t)pal33;                              // 3723 STA $0F81,X
        int dst33 = (BR_CGRAM_BASE + 0x102 + pal33 * 16) & 0xFFFF;                    // 372B-3735 (*16, +2, +$2100)
        int src33 = r[FV_OBJ_PAL_OFFSET + idx] | (r[FV_OBJ_PAL_OFFSET + 1 + idx] << 8);          // 3738 LDA $1400,X (16-bit)
        for (int k = 0; k < 0x18; k++) {                               // 373D LDA #0017 -> 24 bytes
          int s = 0x240000 + ((src33 + k) & 0xFFFF);
          r[(dst33 + k) & 0xFFFF] = (s < romLen) ? MR(s) : 0;         // 3740 MVN $7E,$E4
        }
        for (int k = 0; k < 0x18; k++) {                               // 3743 PLX/PLA -- the same
          int s = 0x240000 + ((src33 + k) & 0xFFFF);                   //   source again, dest + $200
          r[(dst33 + CGRAM_LIVE_AFTER_BASE + k) & 0xFFFF] = (s < romLen) ? MR(s) : 0; // 374D MVN $7E,$E4
        }
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;        // 3753 LDX $C7 / 3755 SEC
      }
      default: return 0;
  }
  *out = h;
  return 1;
}

// 0xE6/0xF4/0xE7 (C0/3DF4 / 3D84 / 3E30) -- the layer drift, the auto-scroll mode and the camera scroll-to.
int CtVmScrollFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_SCROLL_TO:
        // C0/3E30: a three-state op on the counter $1D00: 0 -> 3E41 arms (both operands doubled into $1D02/$1D03, INC
        // the counter, clear $011F) and parks (3E59); 1 -> parks, no writes; otherwise 3E38 clears the counter, ip+3,
        // SEC. events.md.
        if (r[FV_CAM_SEEK_STATE] == 0) {
          r[FV_CAM_SEEK_TARGET_X] = (uint8_t)(script[((ip + 1) & 0xFFFF)] << 1);   // 3E43-3E48
          r[FV_CAM_SEEK_TARGET_Y] = (uint8_t)(script[((ip + 2) & 0xFFFF)] << 1);   // 3E4C-3E51
          r[FV_CAM_SEEK_STATE] = (uint8_t)(r[FV_CAM_SEEK_STATE] + 1);                           // 3E54 INC $1D00
          r[FR_PLAYER_CONTROL] = 0x00;                                               // 3E57 STZ $1F
          h.ip = ip; h.carry = 0; h.ok = 1; break;
        }
        if (r[FV_CAM_SEEK_STATE] == 1) { h.ip = ip; h.carry = 0; h.ok = 1; break; }  // 3E36 -> 3E59
        r[FV_CAM_SEEK_STATE] = 0x00;                                                 // 3E38 STZ $1D00
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      case FOP_SET_SCROLL_DRIFT: {
        // C0/3DF4: write one 16-bit value into up to three scroll registers selected by a mask. Five bytes: the value
        // at ip+1, the mask at ip+3, and a byte at ip+4 for $1D4D. Mask bits 0/1/2 gate $1D24/$1D26/$1D28, each a
        // 16-bit LDY $DB / STY with the same value.
        int v = script[ip + 1] | (script[ip + 2] << 8);
        int mask = script[ip + 3];
        PUT16(r, TMP_DRIFT_SPEED, v);                                   // 3DFC STA $DB (16-bit)
        r[TMP_DRIFT_MASK] = (uint8_t)mask;                              // 3E06 STA $D9 (8-bit)
        r[FV_SCROLL_DRIFT_FRAMES] = script[ip + 4];                   // 3E0D STA $1D4D
        if (mask & 0x01) { r[FV_SCROLL_DRIFT] = (uint8_t)v; r[FV_SCROLL_DRIFT + 1] = (uint8_t)(v >> 8); }   // 3E18 STY
        if (mask & 0x02) { r[FV_SCROLL_DRIFT + 2] = (uint8_t)v; r[FV_SCROLL_DRIFT + 3] = (uint8_t)(v >> 8); }   // 3E21
        if (mask & 0x04) { r[FV_SCROLL_DRIFT + 4] = (uint8_t)v; r[FV_SCROLL_DRIFT + 5] = (uint8_t)(v >> 8); }   // 3E2A
        h.ip = (ip + 5) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      case FOP_SET_AUTO_SCROLL: {
        // C0/3D84: set $01BC. STA $BC / BNE ->3D94 skips the next two stores for a non-zero operand, so $1D4E/$1D4F
        // are cleared (with A = 0) only by an operand of 0. Two bytes, ip+2, SEC.
        int v = script[ip + 1];          // 3D86
        r[FV_AUTO_SCROLL_ON] = (uint8_t)v;                            // 3D8A STA $BC
        if (v == 0) { r[FV_AUTO_SCROLL_DELTA] = 0x00; r[FV_AUTO_SCROLL_DELTA + 1] = 0x00; }             // 3D8E / 3D91
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;
      }
      default: return 0;
  }
  *out = h;
  return 1;
}
