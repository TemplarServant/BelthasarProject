// room_tilecopy.c - blocks of the map copied while the room runs (ops E4 and E5).
#include "field_vm.h"   // the field's work-RAM bytes by name (P1)
#include "battle_ram.h"
#include "field_ram.h"
#include "move_priv.h"

// The scratch of the map copies, C0/AF4E.
enum {
  TMP_COPY_COLS      = 0x01DB,   // word: the rectangle's width less one (C0/AFB6, B02E, B09F)
  TMP_COPY_ROWS_LEFT = 0x01DD,   // word: the rows still to copy after this one, the height less one at first (C0/AFBD, B0A6), counted down (C0/AFFE, B0CB)
  TMP_COPY_COLS_LEFT = 0x01E3,   // the columns still to merge in this row (C0/AFDC, AFF4)
  TMP_COPY_COLS_LEFT_HI = 0x01E4,   // its high byte, cleared with the other two counts' (C0/AFAF) though this count is read as one byte
  TMP_COPY_SRC_COL   = 0x01DF,   // word: the column each row of the source begins at (C0/AFC7, B00A); C0/B0B3 stores it with the plane's own column added, and nothing reads that
  TMP_COPY_DST_COL   = 0x01E1,   // word: ...and of the destination (C0/AFCF, B015; C0/B0BE)
  TMP_COPY_BIT       = 0x01D9,   // the bit taken from the source's cell, ORed into the destination's (C0/AFE3, AFEA)
  TMP_COPY_PLANE     = 0x01F0,   // word: the map plane to copy in, added to both corners (C0/AF5A `STX $F0`, C0/B0AD, B0B8 `ADC $F0`)
};

// C0/B096: the 2D block move behind op 0xE4. Copies a tile rectangle within bank $7E one row at a time with
// MVN $7E,$7E. The rect is staged in DP: $013E/$013F = (x1,y1), $0140/$0141 = (x2,y2) inclusive, $0142/$0143 =
// (xd,yd). `base` is the plane the caller selected. A row is base + y*$100 + x, so the 16-bit LDA $3E is already
// the offset; the row advance backs up by width+1 and adds $100.
static void ctB096(uint8_t* r, int base) {
  r[TMP_COPY_COLS + 1] = 0x00;                        // B096 STZ $DC -- 8-bit, A is narrow here
  r[TMP_COPY_ROWS_LEFT + 1] = 0x00;                   // B098 STZ $DE
  r[TMP_COPY_COLS] = (uint8_t)((r[FV_TILE_COPY_SRC_END] - r[FV_TILE_COPY_SRC]) & 0xFF);   // B09A/B09D SEC/SBC -- 8-bit, width
  r[TMP_COPY_ROWS_LEFT] = (uint8_t)((r[FV_TILE_COPY_SRC_END + 1] - r[FV_TILE_COPY_SRC + 1]) & 0xFF);   // B0A1/B0A4 -- 8-bit, height
  // B0A8 REP #20: 16-bit from here to B0E3.
  int src = ((r[FV_TILE_COPY_SRC] | (r[FV_TILE_COPY_SRC + 1] << 8)) + base) & 0xFFFF;   // B0AA/B0AD/B0AF TAX
  { int v = src & 0x00FF;                             // B0B0 AND #00FF / B0B3 STA $DF -- 16-bit; not read
    PUT16(r, TMP_COPY_SRC_COL, v); }                           // here, but still a write
  int dst = ((r[FV_TILE_COPY_DST] | (r[FV_TILE_COPY_DST + 1] << 8)) + base) & 0xFFFF;   // B0B5/B0B8/B0BA TAY
  { int v = dst & 0x00FF;                             // B0BB / B0BE STA $E1 -- 16-bit, also dead
    PUT16(r, TMP_COPY_DST_COL, v); }
  for (;;) {
    int n = r[TMP_COPY_COLS] | (r[TMP_COPY_COLS + 1] << 8);   // B0C0 LDA $DB -- 16-bit
    for (int k = 0; k <= n; k++)                      // B0C3 MVN moves A+1 bytes
      r[(dst + k) & 0xFFFF] = r[(src + k) & 0xFFFF];  //   both banks are $7E, so offset 0 in the image
    src = (src + n + 1) & 0xFFFF;                     // MVN leaves X and Y at end+1
    dst = (dst + n + 1) & 0xFFFF;
    int hh = r[TMP_COPY_ROWS_LEFT] | (r[TMP_COPY_ROWS_LEFT + 1] << 8);   // B0C7 LDA $DD -- 16-bit
    if (hh == 0) break;                               // B0C9 BEQ ->B0E3
    // Note: B0CB DEC $DD is 16-bit here and writes $01DE too; the same `C6 DD` in the bit-6/7 merges runs with
    // A 8-bit.
    hh = (hh - 1) & 0xFFFF;
    PUT16(r, TMP_COPY_ROWS_LEFT, hh);
    int wd = r[TMP_COPY_COLS] | (r[TMP_COPY_COLS + 1] << 8);
    src = (src - wd - 1 + 0x100) & 0xFFFF;            // B0CD-B0D6 TXA/SBC/DEC/ADC #0100/TAX
    dst = (dst - wd - 1 + 0x100) & 0xFFFF;            // B0D7-B0E0, the same for the destination
  }
}                                                     // B0E3 SEP #20 / B0E5 RTS

// C0/AFAB and C0/B023: the inline blocks bits 6 and 7 of the mask run instead of C0/B096. Identical bodies except
// for two immediates; they merge one bit per tile into the $7E:30C0 plane, keeping the other seven, and add no
// base ($01F0 is ignored; the plane is fixed in the opcodes).
static void ctAF4EMergeBit(uint8_t* r, int andSrc, int andDst) {
  r[TMP_COPY_COLS + 1] = 0x00; r[TMP_COPY_ROWS_LEFT + 1] = 0x00;   // AFAB / AFAD
  r[TMP_COPY_COLS_LEFT_HI] = 0x00;                    // AFAF
  r[TMP_COPY_COLS] = (uint8_t)((r[FV_TILE_COPY_SRC_END] - r[FV_TILE_COPY_SRC]) & 0xFF);   // AFB1-AFB6 width
  r[TMP_COPY_ROWS_LEFT] = (uint8_t)((r[FV_TILE_COPY_SRC_END + 1] - r[FV_TILE_COPY_SRC + 1]) & 0xFF);   // AFB8-AFBD height
  int x = r[FV_TILE_COPY_SRC] | (r[FV_TILE_COPY_SRC + 1] << 8);               // AFC1 TAX -- the raw corner, no `ADC $F0`
  { int v = x & 0x00FF;                               // AFC4 / AFC7 STA $DF -- 16-bit, read back:
    PUT16(r, TMP_COPY_SRC_COL, v); }                           //   the row advance ORs it back in
  int y = r[FV_TILE_COPY_DST] | (r[FV_TILE_COPY_DST + 1] << 8);               // AFC9 TAY
  { int v = y & 0x00FF;                               // AFCC / AFCF STA $E1 -- 16-bit, also live
    PUT16(r, TMP_COPY_DST_COL, v); }
  for (;;) {
    r[TMP_COPY_COLS_LEFT] = r[TMP_COPY_COLS];         // AFDA/AFDC -- column counter, reset per row
    for (;;) {
      int s = r[(FR_TILE_PROP0 + x) & 0xFFFF] & andSrc;   // AFDE / AFE1 AND #01 (or #02 for bit 7)
      r[TMP_COPY_BIT] = (uint8_t)s;                   // AFE3
      int d = r[(FR_TILE_PROP0 + y) & 0xFFFF];        // AFE5
      r[(FR_TILE_PROP0 + y) & 0xFFFF] = (uint8_t)((d & andDst) | s);   // AFE8 AND #FE / AFEA ORA / AFEC
      // The merge runs width+1 times but INX/INY only width times: the counter is tested before the decrement.
      if (r[TMP_COPY_COLS_LEFT] == 0) break;          // AFEF / AFF1 BEQ ->AFFA
      r[TMP_COPY_COLS_LEFT] = (uint8_t)(r[TMP_COPY_COLS_LEFT] - 1);   // AFF3 DEC A / AFF4
      x = (x + 1) & 0xFFFF; y = (y + 1) & 0xFFFF;     // AFF6 INX / AFF7 INY
    }
    if (r[TMP_COPY_ROWS_LEFT] == 0) break;            // AFFA / AFFC BEQ ->B01A
    r[TMP_COPY_ROWS_LEFT] = (uint8_t)(r[TMP_COPY_ROWS_LEFT] - 1);   // AFFE `C6 DD` -- 8-bit here, unlike B0CB
    // B000 REP #20, then the row advance masks rather than subtracts: keep the new row, restore the saved
    // starting column from $01DF / $01E1.
    x = (((x + 0x100) & 0xFF00) | (r[TMP_COPY_SRC_COL] | (r[TMP_COPY_SRC_COL + 1] << 8))) & 0xFFFF;   // B002-B00C
    y = (((y + 0x100) & 0xFF00) | (r[TMP_COPY_DST_COL] | (r[TMP_COPY_DST_COL + 1] << 8))) & 0xFFFF;   // B00D-B017
  }
}

// C0/AF4E: eight bit tests on $0144, applied in ascending order and cumulative (one op can move six planes and
// merge two bits). Bits 0-5 pick a base and call C0/B096; bits 6 and 7 run the inline merges above.
static void ctVmAF4E(uint8_t* r) {
  if (r[FV_TILE_COPY_PLANE_MASK] == 0) return;                         // AF4E / AF50 BNE / AF52 RTS -- no writes
  static const int BASE[6] = { FR_MAP_BG1_CELLS, FR_MAP_BG2_CELLS, FR_MAP_BG3_CELLS, FR_TILE_PROP0, FR_TILE_PROP1, FR_TILE_PROP2 };
  for (int b = 0; b < 6; b++) {                       // AF53/AF61/AF6F/AF7D/AF8B/AF99
    if (!(r[FV_TILE_COPY_PLANE_MASK] & (1 << b))) continue;            // `89 xx BIT #imm` sets only Z -> BEQ = clear
    r[TMP_COPY_PLANE] = (uint8_t)BASE[b];             // AF5A STX $F0 -- 16-bit, both bytes
    r[TMP_COPY_PLANE + 1] = (uint8_t)(BASE[b] >> 8);
    ctB096(r, BASE[b]);                               // AF5C / AF6A / AF78 / AF86 / AF94 / AFA2
  }
  if (r[FV_TILE_COPY_PLANE_MASK] & 0x40) ctAF4EMergeBit(r, 0x01, 0xFE);   // AFA7 -> AFAB, plane bit 0
  if (r[FV_TILE_COPY_PLANE_MASK] & 0x80) ctAF4EMergeBit(r, 0x02, 0xFD);   // B01D -> B023, plane bit 1
}

// C0/3D97: op 0xE4, the immediate scripted tile copy: eight bytes, CLC; op 0xE5's operands, but it runs JSR C0/AF4E
// itself and does not write $0145. `script` is the image the IP indexes ($7F:2001). field_tile_copy_e4.md.
void CtVmTileCopyE4(uint8_t* r, const uint8_t* script, int ip) {
  int a = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);
  r[FV_TILE_COPY_SRC] = (uint8_t)a; r[FV_TILE_COPY_SRC + 1] = (uint8_t)(a >> 8);        // 3D9B / 3D9F (16-bit)
  int b2 = script[(ip + 3) & 0xFFFF] | (script[(ip + 4) & 0xFFFF] << 8);
  r[FV_TILE_COPY_SRC_END] = (uint8_t)b2; r[FV_TILE_COPY_SRC_END + 1] = (uint8_t)(b2 >> 8);      // 3DA3 / 3DA7
  int c = script[(ip + 5) & 0xFFFF] | (script[(ip + 6) & 0xFFFF] << 8);
  r[FV_TILE_COPY_DST] = (uint8_t)c; r[FV_TILE_COPY_DST + 1] = (uint8_t)(c >> 8);        // 3DAB / 3DAF
  r[FV_TILE_COPY_PLANE_MASK] = script[(ip + 7) & 0xFFFF];                        // 3DB5 / 3DB9 (8-bit, unmasked)
  r[FV_SCRIPT_IP_SPILL] = (uint8_t)(ip + 7);                                // 3DBB STX $C7 -- 16-bit, and
  r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)((ip + 7) >> 8);                         //   needed because AF4E eats X
  ctVmAF4E(r);                                                  // 3DBD JSR C0/AF4E
}

// C0/3DC5: op 0xE5, stage a tile copy. Eight bytes: three 16-bit operands into $013E/$0140/$0142 and one byte
// into $0144, whose low three bits go to $0145 (its only writer; C0/179A reads it as the style of the BG
// re-upload). No copy here: 3DEF TSB $17 sets $0117 bit 5 and the main loop's C0/1770 copies (C0/1790 JSR
// C0/AF4E) at the start of the next frame. Exits CLC.
void CtVmTileStageE5(uint8_t* r, const uint8_t* script, int ip) {
  int a = script[(ip + 1) & 0xFFFF] | (script[(ip + 2) & 0xFFFF] << 8);
  int b2 = script[(ip + 3) & 0xFFFF] | (script[(ip + 4) & 0xFFFF] << 8);
  int c  = script[(ip + 5) & 0xFFFF] | (script[(ip + 6) & 0xFFFF] << 8);
  int m  = script[(ip + 7) & 0xFFFF];
  r[FV_TILE_COPY_SRC] = (uint8_t)a;  r[FV_TILE_COPY_SRC + 1] = (uint8_t)(a >> 8);         // 3DCD STA $3E (16-bit)
  r[FV_TILE_COPY_SRC_END] = (uint8_t)b2; r[FV_TILE_COPY_SRC_END + 1] = (uint8_t)(b2 >> 8);        // 3DD5 STA $40
  r[FV_TILE_COPY_DST] = (uint8_t)c;  r[FV_TILE_COPY_DST + 1] = (uint8_t)(c >> 8);         // 3DDD STA $42
  r[FV_TILE_COPY_PLANE_MASK] = (uint8_t)m;                                         // 3DE7 STA $44 (8-bit)
  r[FV_TILE_COPY_STYLE] = (uint8_t)(m & 0x07);                                // 3DE9 AND #07 / 3DEB STA $45
  r[FR_TRANSFER_REQ] = (uint8_t)(r[FR_TRANSFER_REQ] | 0x20);                        // 3DED LDA #20 / 3DEF TSB $17
}

void CtVmTileCopyAF4E(uint8_t* r) { ctVmAF4E(r); }
