// obj_draw.c - the objects' draw list and their pieces' way to the OAM.
#include "draw_list.h"   // whose each OAM entry is, recorded at the copy
#include "bank7f_ram.h"
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "move_priv.h"

// C0/B788 (reposition) and C0/B8CA (instantiate): class 0's two OAM emitters (anim_drain_cad9.md sec. 13-14). They
// write +0/+1 of the record; B7D9/B836 classify the screen Y ($C5/$C6): path A >= $100, B $80..$FF, C <= $7F.
// ctOamClamp: the Y clamp per class and path; `d` = the record's Y displacement, `sy` = the screen Y.
static int ctOamClamp(int cls, int mode, int isRep, int d, int sy) {
  int t = d + (sy & 0xFF), c = t > 0xFF, y = t & 0xFF;      // CLC / ADC $C5
  if (cls == 0) {
    if (mode == 0) return (c && y >= 0xE0) ? y : 0xE0;      // B7DD/B922: BCC->E0, >=E0 keep
    if (mode == 1) return (!c || y < 0xE0) ? y : 0xE0;      // B83A/B9A5: BCC keep, <E0 keep
    return ((y & 0x80) == 0 || y >= 0xE0) ? y : 0xE0;       // B882/B9F7: BPL keep, >=E0 keep
  }
  if (cls == 1) {
    if (mode == 0) return (c && y >= 0xE0) ? y : 0xE0;      // BC50/BF1C -- same as class 0's A
    if (mode == 1) return (y < 0xE0) ? y : 0xE0;            // BB00/BD80 -- no carry test
    // Mode 2 differs between the emitters: only the reposition one pre-tests the displacement's sign (BB7F BMI
    // ->BB88), so a non-negative d that does not carry is kept (BB84 BCC ->BB93). BE46 has no pre-test.
    if (isRep && !(d & 0x80) && !c) return y;
    return ((y & 0x80) == 0 || y >= 0xE0) ? y : 0xE0;       // BB8B / BE49
  }
  if (cls == 3) {   // C0/C73A's three paths, each read at its own entry (they match class 2's)
    if (mode == 0) return (!c && (y & 0x80) == 0) ? y : 0xE0; // C826 BCS ->#E0 / C828 BPL keep
    if (mode == 1) return y;                                  // C7E2-C7E8: no clamp
    return ((y & 0x80) == 0 || y >= 0xE0) ? y : 0xE0;         // C805 BPL keep / C807 CMP #E0 BCS keep
  }
  if (mode == 0) return (!c && (y & 0x80) == 0) ? y : 0xE0; // C209/C5C1: BCS->E0, BPL keep
  if (mode == 1) return y;                                  // C0CD/C3A5: no clamp
  return ((y & 0x80) == 0 || y >= 0xE0) ? y : 0xE0;         // C13B/C483
}

void ctOamEmit(uint8_t* r, int cls, int pieces, int instantiate) {
  int w = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                       // $6D/$6E, X 16-bit throughout
  int sy = (r[FV_OBJ_SCREEN_Y + w] | (r[FV_OBJ_SCREEN_Y + 1 + w] << 8)) & 0x01FF;   // B78F $C5 = screen Y, 9 bits
  int sx = r[FV_OBJ_SCREEN_X + w] | (r[FV_OBJ_SCREEN_X + 1 + w] << 8);              // B798 $C3 = screen X
  int base = r[FV_OBJ_TEMPLATE_OFFSET + w] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + w] << 8);            // B7A0 $D9 = the record base
  // These three are stores into the direct page (D = $0100), all 16-bit (REP #20 from B78D). $01D9 is the byte a
  // frame ends on (the last emit's record base); $01C6 is the mode the Y half reads back as $C6 != 0.
  PUT16(r, TMP_PIECE_SCREEN_Y, sy);                           // B796 STA $C5
  PUT16(r, TMP_PIECE_SCREEN_X, sx);                           // B79C STA $C3
  r[TMP_PIECE_HIGH_BITS] = 0;             r[TMP_PIECE_X_BIT8] = 0;   // B79E STZ $E5 (16-bit: clears the pair)
  PUT16(r, TMP_PIECE_GROUP, base);                            // B7A4 STA $D9
  #define CT_LIVE(o)  r[B7_IMAGE((B7_OBJ_PIECES_LIVE + base + (o)) & 0xFFFF)]
  #define CT_STAGE(o) r[B7_IMAGE((B7_OBJ_PIECES_STAGED + base + (o)) & 0xFFFF)]
  // The X half runs in groups of four, each walking its pieces backwards and ending in its own ORA #$AA and
  // high-table store. The destinations are not contiguous: class 2's third byte goes to $4B40 (C0BA / C310 family).
  static const int HIDST[3][3] = { { B7_OBJ_HIGH_PAIR_A, 0, 0 }, { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, 0 },
                                   { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, B7_OBJ_HIGH_PAIR_C } };
  for (int g = 0; g * 4 < pieces; g++) {
  // The accumulator is in the direct page: B7B9 STA $E6 (this piece's X bit 8), B7BB-B7BF A = ($E5 << 2) | $E6,
  // and B7C5 STA $E5 for every piece but the group's last (CPX $D9 / BEQ comes first). So a group leaves $E5 = the
  // bits of its first three pieces and $E6 = the last piece's bit.
  int hi = 0, hiBeforeLast = 0, bit = 0;
  // From the second group on the loop's end is a direct-page word too: BAB6 `STZ $E5`, then BABA-BAC0 `LDA $D9 / CLC /
  // ADC #0020 / STA $E7` (16-bit; the third group's C087 adds #0040), the `CPX $E7` the group's last piece meets.
  if (g) { int eb = (base + 0x20 * g) & 0xFFFF; PUT16(r, TMP_PIECE_GROUP_END, eb); }
  for (int e = g * 4 + 3; e >= g * 4; e--) {                  // B7A6 starts at the last piece
    int o = e * 8;
    int xd;
    if (instantiate) {                                        // B8ED LDA $4802,X / STA $4BC2,X
      xd = CT_STAGE(o) | (CT_STAGE(o + 1) << 8);
      CT_LIVE(o + 2) = (uint8_t)xd; CT_LIVE(o + 3) = (uint8_t)(xd >> 8);
    } else {                                                  // B7AB LDA $4BC2,X
      xd = CT_LIVE(o + 2) | (CT_LIVE(o + 3) << 8);
    }
    int s = (xd + sx) & 0xFFFF;                               // B7AF ADC $C3
    CT_LIVE(o) = (uint8_t)s;                                  // B7B3 STA $4BC0,X -> +0
    bit = (s >> 8) & 1;                                       // B7B6 XBA / B7B7 AND #01 / B7B9 STA $E6
    hiBeforeLast = hi;
    hi = ((hi << 2) | bit) & 0xFF;                            // B7BB-B7BF, 2 bits per sprite
  }
  r[TMP_PIECE_HIGH_BITS] = (uint8_t)hiBeforeLast; r[TMP_PIECE_X_BIT8] = (uint8_t)bit;   // B7C5 STA $E5 (not on the last) / B7B9 STA $E6
  r[B7_IMAGE((HIDST[cls][g] + w) & 0xFFFF)] = (uint8_t)(hi | 0xAA);     // B7D0 ORA / B7D4 STA
  }
  // The Y half. `mode` 0 = B7DD/B922 ($C6 != 0), 1 = B83A/B9A5 ($C6 == 0 and screen-Y bit7 set),
  // 2 = B882/B9F7 ($C6 == 0, bit7 clear). All three clamp to #$E0 but on different conditions.
  int mode = ((sy >> 8) & 1) ? 0 : ((sy & 0x80) ? 1 : 2);     // B7D9 LDA $C6 / B836 LDA $C5 BPL
  // The spare record is class 0's alone, on path A (5/4/4 records for class 0, 8/8/8 for class 1, 12/12/12 for
  // class 2).
  int yPieces = pieces + (cls == 0 && mode == 0);
  for (int e = 0; e < yPieces; e++) {
    int o = e * 8;
    int yd;
    if (instantiate && e < pieces) { yd = CT_STAGE(o + 2); CT_LIVE(o + 4) = (uint8_t)yd; }  // B922
    else if (instantiate) yd = CT_LIVE(o + 4);            // no staged record for the spare
    else               yd = CT_LIVE(o + 4);                                   // B7DD
    CT_LIVE(o + 1) = (uint8_t)ctOamClamp(cls, mode, !instantiate, yd, sy);   // -> +1
  }
  if (instantiate)                                            // B983 LDA $4806,X / STA $4BC6,X --
    for (int e = 0; e < pieces; e++) {                        //   a 16-bit copy moving +6 AND +7
      int o = e * 8;
      CT_LIVE(o + 6) = CT_STAGE(o + 4); CT_LIVE(o + 7) = CT_STAGE(o + 5);
    }
  #undef CT_LIVE
  #undef CT_STAGE
}

// ---- C0/C73A: class 3's emitter and its whole release (anim_drain_cad9.md sec. 15) ----
// A tail call from B701 (B712 BNE ->B785 / B785 BRL C73A): one emitter (C0/C6E7, six groups of four pieces, the live
// records $4BC2,X), no free, no $80 stamp. The carry: path A (C820) the last record's ADC $C5 (C97D); paths B and C
// the final 16-bit ADC #0008 on X (C7EF / C814).
int ctOamEmitClass3(uint8_t* r) {
  int w = r[FR_CURRENT_OBJECT] | (r[FR_CURRENT_OBJECT + 1] << 8);                       // C741 LDX $6D -- X 16-bit (C0/00D9)
  int sy = (r[FV_OBJ_SCREEN_Y + w] | (r[FV_OBJ_SCREEN_Y + 1 + w] << 8)) & 0x01FF;   // C743 LDA $000A80,X / C747 AND #01FF
  int sx = r[FV_OBJ_SCREEN_X + w] | (r[FV_OBJ_SCREEN_X + 1 + w] << 8);              // C74C LDA $000A00,X
  int base = r[FV_OBJ_TEMPLATE_OFFSET + w] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + w] << 8);            // C752 LDA $001700,X / C756 TAX
  PUT16(r, TMP_PIECE_SCREEN_Y, sy);                           // C74A STA $C5 -- 16-bit, bit 8 -> $C6
  PUT16(r, TMP_PIECE_SCREEN_X, sx);                           // C750 STA $C3
  #define CT_LIVE3(o) r[B7_IMAGE((B7_OBJ_PIECES_LIVE + base + (o)) & 0xFFFF)]
  static const int HIDST3[6] = { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, B7_OBJ_HIGH_PAIR_C, B7_OBJ_HIGH_PAIR_C + 1, B7_OBJ_HIGH_PAIR_E, B7_OBJ_HIGH_PAIR_E + 1 };
  for (int g = 0; g < 6; g++) {
    int gb = (base + g * 0x20) & 0xFFFF;                      // C765-C76A TXA / CLC / ADC #0020
    PUT16(r, TMP_PIECE_GROUP, gb);                            // C75A STX $D9 (after the JSR, 16-bit)
    int hi = 0;
    for (int e = 0; e < 4; e++) {                             // C6E7, FORWARD over the group's four
      int o = g * 0x20 + e * 8;
      int xd = CT_LIVE3(o + 2) | (CT_LIVE3(o + 3) << 8);      // C6E7 LDA $4BC2,X (live, 16-bit)
      int s = (xd + sx) & 0xFFFF;                             // C6EA CLC / C6EB ADC $C3
      CT_LIVE3(o) = (uint8_t)s;                               // C6EF STA $4BC0,X -> +0
      int b8 = (s >> 8) & 1;                                  // C6F2 XBA / C6F3 AND #01
      if (e < 3) r[TMP_PIECE_GROUP_BIT8 + e] = (uint8_t)b8;   // C6F5/C707/C719 STA $E5 / $E6 / $E7
      hi |= b8 << (2 * e);                                    // C72B-C735: piece 0 lands in bits 0-1
    }
    r[B7_IMAGE((HIDST3[g] + w) & 0xFFFF)] = (uint8_t)(hi | 0xAA);     // C737 ORA #AA / C75E STA
  }
  // C7C5-C7DD: X reloads from $1700,X and the Y-range classifier runs on the screen Y as in the other emitters
  // ($C6 != 0 -> path A, then $C5 bit 7 picks B over C).
  int mode = ((sy >> 8) & 1) ? 0 : ((sy & 0x80) ? 1 : 2);     // C7D0 LDA $C6 / C7D7 LDA $C5 BMI
  for (int e = 0; e < 24; e++) {                              // 24 on every path (C820 unrolled, #18)
    int o = e * 8;
    CT_LIVE3(o + 1) = (uint8_t)ctOamClamp(3, mode, 1, CT_LIVE3(o + 4), sy);   // -> +1
  }
  if (mode == 0)                                              // path A: the last ADC $C5 is the flag
    return ((CT_LIVE3(23 * 8 + 4) + (sy & 0xFF)) > 0xFF) ? 1 : 0;             // C97C-C97F
  r[TMP_PIECE_RECORDS_LEFT] = 0;                              // C7E0/C7FD STA $C9 = #18, C7F5/C81A
  return ((base + 24 * 8) > 0xFFFF) ? 1 : 0;                  //   DEC it to 0; C7EF/C814 ADC #0008
  #undef CT_LIVE3
}
// C0/B309's stage 2, the copy (oam.md "C0/B309's stage 2 is a copy"): an accepted object's records at $7F:4BC0 +
// $1700,X go to the OAM mirror at the group's main cursor (B36E / B374 / B37A / B380; 4 / 8 / 12 / 24 pieces by
// class) and one high byte a group of four to the high cursor.
static void ctOamStage2Copy(uint8_t* r, int obj, int cls, int ent, int mc, int hc) {
  // What the records show: one writer's run of pieces, or nobody can say (its frame FF).
  CtRecordOf of = cls == 3 ? (CtRecordOf){ (int16_t)(obj >> 1), 0, 0 } : *ctRecord(r, obj, 0);
  for (int e = 1; cls != 3 && e < 4 * ent; e++) {
    const CtRecordOf* q = ctRecord(r, obj, e);
    if (q->by != of.by || q->frame != of.frame || q->piece != of.piece + e) of.by = -1;
  }
  if (of.by < 0) of = (CtRecordOf){ -1, 0xFF, 0 };
  static const int HIDST[4][6] = { { B7_OBJ_HIGH_PAIR_A },
                                   { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1 },
                                   { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, B7_OBJ_HIGH_PAIR_C },
                                   { B7_OBJ_HIGH_PAIR_A, B7_OBJ_HIGH_PAIR_A + 1, B7_OBJ_HIGH_PAIR_C, B7_OBJ_HIGH_PAIR_C + 1, B7_OBJ_HIGH_PAIR_E, B7_OBJ_HIGH_PAIR_E + 1 } };
  int base = r[FV_OBJ_TEMPLATE_OFFSET + obj] | (r[FV_OBJ_TEMPLATE_OFFSET + 1 + obj] << 8);
  for (int e = 0; e < 4 * ent; e++) {
    int o = B7_IMAGE((B7_OBJ_PIECES_LIVE + base + e * 8) & 0xFFFF), m = (mc + e * 4) & 0xFFFF;
    r[m] = r[o]; r[(m + 1) & 0xFFFF] = r[o + 1]; r[(m + 2) & 0xFFFF] = r[o + 6]; r[(m + 3) & 0xFFFF] = r[o + 7];
  }
  for (int g = 0; g < ent; g++) r[(hc + g) & 0xFFFF] = r[B7_IMAGE((HIDST[cls][g] + obj) & 0xFFFF)];
  CtDrawListPlaced(r, (CtFieldDraw){ (int16_t)(obj >> 1), of.by, of.frame, of.piece, (uint8_t)((mc - BR_OAM_MIRROR) >> 2), (uint8_t)(4 * ent) });          // (here, not at the pass's end: the next object may write these records)
}
// ---- C0/B271: the draw pass, ported for the arena lifecycle ----
// Ported: the per-group cursor init (B271-B2A3), the bucket walk (B2A5-B2C2), the B701 gate (C0/B309), stage 2's
// cursor bookkeeping (B341 / B397 / B3BB) and the hide-the-stale-tail loops (B2C4-B306). `unresolved` (may be NULL)
// counts objects whose B701 gate could not be decided. oam.md.
int gCtDrawSkipped;   // objects the B701 gate refused (SEC) on the last pass -- see --sweepdraw
// Cumulative trips of the draw walk's non-convergence guard, reported by Belthasar's worldtest so the guard cannot
// hide a corrupted list.
int gCtDrawRunaway;
int gCtDrawClsMask;   // bitmask of the sprite classes that reached the draw list, i.e. the classes whose OAM bytes
                      // a lockstep check can compare
int CtAnimDrawPass(uint8_t* r, int* unresolved) {
  int drawn = 0, unres = 0; gCtDrawSkipped = 0; gCtDrawClsMask = 0;
  r[FV_OAM_HIGH_CURSOR_GROUP_C] = 0x01; r[FV_OAM_HIGH_CURSOR_GROUP_C + 1] = 0x09;                      // B271 LDX #0901 / B274 STX $89
  // ($83 / $84, $87 / $88 and $8B / $8C keep their numbers: the ROM proves no single meaning for them.)
  r[0x018B] = 0x00; r[0x018C] = 0x00;                      // B276 / B279
  r[FV_OAM_HIGH_CURSOR_MAIN] = 0x07; r[FV_OAM_HIGH_CURSOR_MAIN + 1] = 0x09;                      // B27B LDX #0907 / B27E STX $81
  r[0x0183] = 0x00; r[0x0184] = 0x00;                      // B280 / B283
  r[FV_OAM_HIGH_CURSOR_GROUP_B] = 0x1A; r[FV_OAM_HIGH_CURSOR_GROUP_B + 1] = 0x09;                      // B285 LDX #091A / B288 STX $85
  r[0x0187] = 0x00; r[0x0188] = 0x00;                      // B28A / B28D
  r[TMP_OAM_CURSOR_GROUP_C] = 0x10; r[TMP_OAM_CURSOR_GROUP_C + 1] = 0x07;   // B28F LDX #0710 / B292 STX $DF
  r[TMP_OAM_CURSOR_MAIN] = 0x70; r[TMP_OAM_CURSOR_MAIN + 1] = 0x07;   // B294 LDX #0770 / B297 STX $DB
  r[FR_CURRENT_OBJECT + 1] = 0x00;                                        // B299 LDA #00 / B29E STA $6E ($2183 is a PPU reg)
  r[TMP_OAM_CURSOR_GROUP_B] = 0xA0; r[TMP_OAM_CURSOR_GROUP_B + 1] = 0x08;   // B2A0 LDX #08A0 / B2A3 STX $DD
  CtDrawListBegin(r);
  for (int Y = 0x7E; Y >= 0; Y -= 2) {                     // B2A5 LDY #007E ... B2C0 DEY DEY / BPL
    int obj = r[FV_DRAW_BUCKET_HEAD + Y];                               // B2A8 LDA $0E00,Y
    if (obj & 0x80) continue;                              // B2AB BMI ->B2C0: empty bucket
    int guard = 0;
    for (;;) {
      // Port-side non-convergence guard, not ROM behaviour: the ROM's B2B2 loop is unbounded because its $0E81 chain
      // is always well-formed. If the port's chain is ever corrupted (unlink/relink leaving stale heads), this makes
      // a counted wrong frame (gCtDrawRunaway) instead of a hang; 128 is above any real chain (at most 64 objects).
      if (++guard > 128) { gCtDrawRunaway++; if (unresolved) *unresolved = unres; return -1; }
      r[FR_CURRENT_OBJECT] = (uint8_t)obj;                            // B2AD / B2B9 STA $6D (8-bit)
      int c = CtAnimRelease(r, obj);                        // B309 JSR C0/B701
      if (c < 0) unres++;                                  // an undecided gate (no class produces one now)
      else if (c == 0) {                                   // B30C BCC ->B30F: CLC = draw it
        int prio = r[FV_OBJ_PRIO_MODE + obj] & 0x0C;                 // B334 LDA $0F80,X / B337 AND #0C
        int hi, mn;                                        // the group's (high, main) cursor pair
        if (prio == 0)          { hi = FV_OAM_HIGH_CURSOR_MAIN; mn = TMP_OAM_CURSOR_MAIN; }   // B339 BEQ ->B341
        else if (prio & 0x04)   { hi = FV_OAM_HIGH_CURSOR_GROUP_B; mn = TMP_OAM_CURSOR_GROUP_B; }   // B33B BIT #04 / BNE ->B397
        else                    { hi = FV_OAM_HIGH_CURSOR_GROUP_C; mn = TMP_OAM_CURSOR_GROUP_C; }   // B33F BRA ->B3BB
        // The stride is per class (B309 dispatches on it: B316 / B31C / B323). Group-0 arms: class 0 (B341) writes one
        // high byte and advances $10; class 1 (B3FB) two and $20; class 2 (B4D4) three and $30; class 3 (B5CB) six and
        // $60. So the entry count is 1/2/3/6 by class. oam.md.
        static const int ENT[4] = { 1, 2, 3, 6 };               // B341 / B3FB / B4D4 / B5CB
        int cls = r[FV_OBJ_CLASS + obj] & 3;
        int ent = ENT[cls];                                     // OAM entries this object emits
        gCtDrawClsMask |= 1 << cls;                             // the coverage denominator, see above
        int hc = r[hi] | (r[hi + 1] << 8), mc = r[mn] | (r[mn + 1] << 8);
        ctOamStage2Copy(r, obj, cls, ent, mc, hc);              // (THE OAM MIRROR) the copy, in the same walk
        int h = hc + ent;                                       // B34B/B40A+B40F/B4E8+B4ED+B4F2 INX
        r[hi] = (uint8_t)h; r[hi + 1] = (uint8_t)(h >> 8);
        int m = (mc + 0x10 * ent) & 0xFFFF;                     // B35D / B421 / B4F9-family
        r[mn] = (uint8_t)m; r[mn + 1] = (uint8_t)(m >> 8);
        drawn++;
      }
      else { gCtDrawSkipped++; CtDrawListRefused(obj >> 1); }   // B30E RTS: SEC = this object emits nothing
      obj = r[FV_OBJ_DRAW_NEXT + r[FR_CURRENT_OBJECT]];                         // B2B2 LDX $6D / B2B4 LDA $0E81,X -- re-read
      if (obj & 0x80) break;                               // B2B7 BMI ->B2C0: chain end   $6D, as the ROM does
    }
  }
  // B2C4-B306. Per group: blank the Y byte of every OAM entry between this frame's cursor and the
  // PREVIOUS frame's high-water mark ($017B/$017D/$017F), then publish the new mark. `LDA #E0` is the
  // off-screen Y, `STA $0001,X` is the entry's Y byte, and each loop has its own upper bound so it
  // cannot run into the next group's block.
  { static const int CUR[3] = { TMP_OAM_CURSOR_MAIN, TMP_OAM_CURSOR_GROUP_B, TMP_OAM_CURSOR_GROUP_C };   // B2C4 / B2DC / B2F2, in that order
    static const int MARK[3] = { FR_OAM_MAIN_END_MARK, FR_OAM_GROUP_B_END_MARK, FR_OAM_GROUP_C_END_MARK };
    static const int LIM[3] = { BR_OAM_MIRROR + 0x1A0, BR_OAM_MIRROR + 0x200, BR_OAM_MIRROR + 0x70 };   // B2D3 / B2E9 / B2FF
    for (int g = 0; g < 3; g++) {
      int x = r[CUR[g]] | (r[CUR[g] + 1] << 8);
      int mk = r[MARK[g]] | (r[MARK[g] + 1] << 8);
      for (; x < mk && x < LIM[g]; x += 4)                    // B2C8-B2D6
        r[(x + 1) & 0xFFFF] = 0xE0;
      x = r[CUR[g]] | (r[CUR[g] + 1] << 8);                 // B2D8 LDX $DB (re-read: the loop used a copy)
      r[MARK[g]] = (uint8_t)x; r[MARK[g] + 1] = (uint8_t)(x >> 8);            // B2DA STX $7B
    } }
  CtDrawListEnd(r);
  if (unresolved) *unresolved = unres;
  return drawn;
}

// ---- C0/A98A / C0/A9CD: the Y-sorted sprite list's unlink and link ----
// They bracket C0/AB45 in the movement pass (A835 / A83B, again at A878-A881). $0E00,Y = the bucket heads (bucket =
// ($0A80,X >> 1) & $FE), $0E01,X = the out-of-the-list flag, $0E80,X / $0E81,X = the prev / next links; $80 = none.
// The list is maintained incrementally (`ct.exe --checksort`). field_draw_list_order.md.

// C0/A98A. Removes the object from its bucket. Returns 1 if it did work, 0 if it was already out
// (`$0E01,X` negative -> A991 BMI, an immediate RTS).
int CtObjListUnlink(uint8_t* r, int idx) {
  if (r[FV_OBJ_DRAW_UNLINKED + idx] & 0x80) return 0;                    // A98E/A991: already unlinked
  int prev = r[FV_OBJ_DRAW_PREV + idx];                              // A993
  if (prev & 0x80) {                                       // A996 BPL: negative = we are the head
    int bucket = (r[FV_OBJ_SCREEN_Y + idx] >> 1) & 0xFE;            // A998-A99E (8-bit: the low byte only)
    int next = r[FV_OBJ_DRAW_NEXT + idx];                            // A99F
    r[FV_DRAW_BUCKET_HEAD + bucket] = (uint8_t)next;                    // A9A2: the head becomes our next
    int a = next;
    if (!(next & 0x80)) { a = 0x80; r[FV_OBJ_DRAW_PREV + next] = 0x80; }   // A9A5-A9AC: next is the head now
    r[FV_OBJ_DRAW_NEXT + idx] = (uint8_t)a;                          // A9AD -- `a` is the next value when next was
    r[FV_OBJ_DRAW_UNLINKED + idx] = (uint8_t)a;                          // A9B0    already negative, else $80
    return 1;
  }
  int next = r[FV_OBJ_DRAW_NEXT + idx];                              // A9B6
  r[FV_OBJ_DRAW_NEXT + prev] = (uint8_t)next;                        // A9B9: prev.next = next
  // A9BC-A9C0 TAY / STA $0E80,Y has no sign test, so for the tail (next = $80) the ROM writes prev into $0E80+$80 =
  // $0F00, object 0's activation latch. Kept as the ROM has it.
  r[FV_OBJ_DRAW_PREV + next] = (uint8_t)prev;                        // A9BE: next.prev = prev
  r[FV_OBJ_DRAW_PREV + idx] = 0x80;                                  // A9C3
  r[FV_OBJ_DRAW_NEXT + idx] = 0x80;                                  // A9C6
  r[FV_OBJ_DRAW_UNLINKED + idx] = 0x80;                                  // A9C9
  return 1;
}

// C0/A9CD: inserts the object at the head of the bucket its current screen Y selects. Returns 1 if it linked, 0 if
// it was already in a list ($0E01,X non-negative -> A9D4 BPL). The non-empty arm never writes $0E80,X: our prev is
// $80 from the unlink that preceded.
int CtObjListLink(uint8_t* r, int idx) {
  if (!(r[FV_OBJ_DRAW_UNLINKED + idx] & 0x80)) return 0;                 // A9D1/A9D4: already linked
  int bucket = (r[FV_OBJ_SCREEN_Y + idx] >> 1) & 0xFE;              // A9D6-A9DC
  int head = r[FV_DRAW_BUCKET_HEAD + bucket];                           // A9DD
  if (head & 0x80) {                                       // A9E0 BPL: negative = the bucket is empty
    r[FV_DRAW_BUCKET_HEAD + bucket] = (uint8_t)idx;                     // A9E3
    r[FV_OBJ_DRAW_UNLINKED + idx] = 0x00;                                // A9E6 STZ
    r[FV_OBJ_DRAW_PREV + idx] = 0x80;                                // A9EB
    r[FV_OBJ_DRAW_NEXT + idx] = 0x80;                                // A9EE
    return 1;
  }
  r[FV_OBJ_DRAW_PREV + head] = (uint8_t)idx;                         // A9F6: oldHead.prev = us
  r[FV_OBJ_DRAW_NEXT + idx] = (uint8_t)head;                         // A9FA: our next = oldHead
  r[FV_DRAW_BUCKET_HEAD + bucket] = (uint8_t)idx;                       // AA00: we are the head
  r[FV_OBJ_DRAW_UNLINKED + idx] = 0x00;                                  // AA03 STZ
  return 1;
}

// C0/AB45: the per-object screen position, called from the movement pass (C0/A838, C0/A87E) and from C0/B101: the
// object's $1800/$1880 >> 4 minus the camera ($1D0A/$1D0E * 8 + $1D87/$1D89 & 7), kept to nine bits with bit 8
// forced on a borrow (the >= $100 arm of the OAM emitters' Y clamps). frame_wiring.md.
void CtObjScreenPos(uint8_t* r, int idx) {
  int phx = (r[BR_FIELD_SCROLL_COUNTERS] | (r[BR_FIELD_SCROLL_COUNTERS + 1] << 8)) & 7;                          // AB49 LDA $1D87/AND #0007
  int phy = (r[BR_FIELD_SCROLL_COUNTERS + 2] | (r[BR_FIELD_SCROLL_COUNTERS + 3] << 8)) & 7;                          // AB51
  int camX = ((((r[FR_CAM_LEFT] | (r[FR_CAM_LEFT + 1] << 8)) & 0xFF) << 3) + phx) & 0xFFFF;   // AB59 ASL x3 + $D9
  int camY = ((((r[FR_CAM_TOP] | (r[FR_CAM_TOP + 1] << 8)) & 0xFF) << 3) + phy) & 0xFFFF;   // AB67
  PUT16(r, TMP_SCROLL_PIXEL_X, phx);                                     // the DP scratch the ROM
  PUT16(r, TMP_SCROLL_PIXEL_Y, phy);                                     // leaves behind
  PUT16(r, TMP_CAMERA_X, camX);
  PUT16(r, TMP_CAMERA_Y, camY);
  int wx = (r[MR_FIELD_OBJ_X + idx] | (r[MR_FIELD_OBJ_X + 1 + idx] << 8)) >> 4;              // AB75 LSR A x4
  int sx = (wx - camX) & 0xFFFF;
  if (wx < camX) sx |= 0x0100;                                           // AB7F BCC -> ORA #0100
  sx &= 0x01FF;                                                          // AB84 AND #01FF
  r[FV_OBJ_SCREEN_X + idx] = (uint8_t)sx; r[FV_OBJ_SCREEN_X + 1 + idx] = (uint8_t)(sx >> 8);   // AB87
  int wy = (r[MR_FIELD_OBJ_Y + idx] | (r[MR_FIELD_OBJ_Y + 1 + idx] << 8)) >> 4;              // AB8A
  int sy = (wy - camY) & 0xFFFF;
  if (wy < camY) sy |= 0x0100;                                           // AB94
  sy &= 0x01FF;                                                          // AB99
  r[FV_OBJ_SCREEN_Y + idx] = (uint8_t)sy; r[FV_OBJ_SCREEN_Y + 1 + idx] = (uint8_t)(sy >> 8);   // AB9C
}
