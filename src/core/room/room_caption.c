// room_caption.c - the plane of the captions: its words, its uploads and its op.
#include "rom_tables.h"
#include "field_ops.h"
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "lz.h"          // ct_lz_decompress = the ported JSL C3/0002 the object loader calls
#include "map_known.h"
#include "move_priv.h"

// ---- The caption plane's consumers (disasm/notes/field_caption_plane.md) ----
// The host's VRAM, if it keeps one: a DMA the ROM fires into VRAM (word address, source bytes, byte count). NULL in
// hosts without one (the sweeps, --vm); the WRAM side of every routine below is the same either way.
CtVramSinkFn g_ctVramSink = NULL;
CtSramSinkFn g_ctSramSink = NULL;
void vmVramDma(int word, const uint8_t* src, int bytes) { if (g_ctVramSink) g_ctVramSink(word, src, bytes); }
// C0/75A0 -- the caption buffer's fill: seven MVNs in a doubling ladder, 0x20 bytes from $D2:0000 into $7E:C800, then
// each block copied onto its own tail (0x20, 0x40, 0x80, 0x100, 0x200, 0x400) until $C800-$CFFF are covered. $D2:0000-001F
// is thirty-two zero bytes, so this is a 2048-byte zero fill, read from that source.
static void vmFill75A0(uint8_t* r, const uint8_t* rom, int romLen) {
  CtVmBgWramMark(FV_TILEMAP_STAGE, FV_TILEMAP_STAGE + 0x800, 0);                            // (the caption plane's: gBgKnownW)
  for (int q = 0; q < 0x800; q++)
    r[FV_TILEMAP_STAGE + q] = (rom && 0x120000 + (q & 0x1F) < romLen) ? MR(0x120000 + (q & 0x1F)) : 0;   // a dat-only live run has no ROM
}

// C0/27EB -- a caption line's VRAM address. X (the byte that ended the line) + 1 is the next line's start; the column is
// $0BE3's low five bits, the row $0BE4's low six (the 16-bit `LDA $0BE4` reads $0BE5 too, and `AND #003F` drops it).
static void vm27EB(uint8_t* r, int x) {
  x = (x + 1) & 0xFFFF;                                              // 27EB INX
  r[FV_CAPTION_CURSOR] = (uint8_t)x; r[FV_CAPTION_CURSOR + 1] = (uint8_t)(x >> 8);             // 27EC STX $0BE1
  int col = r[FV_CAPTION_COLUMN] & 0x1F;                                        // 27EF-27F4 (16-bit AND #001F)
  PUT16(r, TMP_CAPTION_COL, col);                                    // 27F7 STA $D9 (D = $0100, 16-bit)
  int va = (((r[FV_CAPTION_ROW] & 0x3F) << 5) + col + 0x7000) & 0xFFFF;      // 27F9-280A ASL x5 / ADC $D9 / ADC #7000
  r[FV_CAPTION_VRAM_ADDR] = (uint8_t)va; r[FV_CAPTION_VRAM_ADDR + 1] = (uint8_t)(va >> 8);           // 280B STA $0BE5
  int n = (0x40 - col - col) & 0xFFFF;                               // 280E-2815 #0040 - $D9 - $D9: the row's bytes
  r[FV_CAPTION_UPLOAD_LEN] = (uint8_t)n; r[FV_CAPTION_UPLOAD_LEN + 1] = (uint8_t)(n >> 8);             // 2817 STA $0BE7   from that column on
  r[FV_CAPTION_ROW] = (uint8_t)(r[FV_CAPTION_ROW] + 1);                              // 281C INC $0BE4 (8-bit)
  r[FR_NMI_TILEMAP_JOB] = (uint8_t)(r[FR_NMI_TILEMAP_JOB] | 0x20);                           // 281F LDA #20 / TSB $46: the NMI's EC77
}

// C0/274D, the main loop's C0/00B4 leg: the caption requests ops 0x2A/0x2B/0x32 leave in $0154 bits 2/3/4 (a line
// first, one line a frame; the clears wait for a frame without one). With none of them, bit 5 (a chest's box) takes
// C0/2758, which closes the box ($0129 = $0D) once the chest's tile $5D/$5E is outside the camera.
// disasm/notes/field_caption_plane.md sec. 2 and 8 trace both. Returns 1 when it ran an arm.
int CtVmCaption274D(uint8_t* r, const uint8_t* rom, int romLen) {
  uint8_t a = r[FR_SCRIPT_REQUEST_FLAGS];
  if (!(a & 0x1C)) {                                                 // 274F BIT #1C / BNE
    if (!(a & 0x20)) return 0;                                       // 2753 BIT #20 / BNE 2758 / RTS
    uint8_t tx = r[FR_CHEST_REQUEST_TILE], ty = r[FR_CHEST_REQUEST_TILE + 1];
    if ((r[FR_CAM_LEFT] >> 1) >= tx || (r[FR_CAM_RIGHT] >> 1) < tx ||           // 2758-2766
        (r[FR_CAM_TOP] >> 1) >= ty || (r[FR_CAM_BOTTOM] >> 1) < ty)             // 2768-2776
      r[MR_FIELD_TEXTBOX_STATE] = 0x0D;                                              // 2779 LDA #0D / STA $29
    return 1;
  }
  if (!(a & 0x10)) {                                                 // 277E BIT #10 / BNE 278F
    r[FR_NMI_TILEMAP_JOB] = (uint8_t)(r[FR_NMI_TILEMAP_JOB] | ((a & 0x0C) << 1));            // 2782 AND #0C / ASL / TSB $46
    vmFill75A0(r, rom, romLen);                                      // 2787 JSR C0/75A0
    r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & ~0x0C);                        // 278A LDA #0C / TRB $54
    return 1;
  }
  CtVmBgWramMark(FV_TILEMAP_STAGE + 0x1000, FV_TILEMAP_STAGE + 0x1800, 0);                                 // (C0/278F's line: gBgKnownW)
  for (int k = 0; k < 0x40; k++)                                     // 2792-27A4: two MVNs of $20 from $D2:0000, the
    r[FV_TILEMAP_STAGE + 0x1000 + k] = (rom && 0x120000 + (k & 0x1F) < romLen) ? MR(0x120000 + (k & 0x1F)) : 0;   // second at Y = $D820
  int x = r[FV_CAPTION_CURSOR] | (r[FV_CAPTION_CURSOR + 1] << 8), w = FV_TILEMAP_STAGE + 0x1000;                  // 27AA-27B5 WMADD = $7E:D800, LDX $0BE1
  for (;;) {
    long at = ROM_CAPTION_TEXT + x;                                         // 27B8 LDA $FDA000,X (long,X: no bank wrap)
    uint8_t c = (rom && at < romLen) ? MR(at) : 0x80;               // (no ROM: no table -- the record ends here)
    if (c & 0x80) {                                                  // 27BC BMI 27E0
      r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] & ~0x10);                      // 27E0 LDA #10 / TRB $54
      vm27EB(r, x);                                                  // 27E4 JSR 27EB
      r[FV_CAPTION_ROW] = (uint8_t)(r[FV_CAPTION_ROW] + 1);                          // 27E7 INC $0BE4
      return 1;
    }
    if (c == 0x2F) { vm27EB(r, x); return 1; }                       // 27BE CMP #2F / BEQ 27EB (27EB's RTS is 274D's)
    uint8_t t = (c == 0x2E) ? 0x1B : (c == 0x20) ? 0x00 : (uint8_t)(c - 0x40);   // 27C2-27D3
    r[w & 0x1FFFF] = t; w++;                                         // 27D5 STA $2180
    r[w & 0x1FFFF] = 0x2C; w++;                                      // 27D8 LDA #2C / STA $2180
    x = (x + 1) & 0xFFFF;                                            // 27DD INX / BRA 27B8
  }
}

// The field NMI's caption arms, C0/EAD1-EB77, by $46's bits: EB46 (08: C0/7F5D, VRAM $7000 <- $7E:C800), EB5A (10:
// C0/7F58, VRAM $7400), EB6E (20: C0/EC77, VRAM $0BE5 <- $7E:D800). One arm per NMI; the 08/10 arms skip
// C0/EB79-EC13. Returns the arm (8, 0x10, 0x20) or 0. field_caption_plane.md.
int CtVmCaptionNmi(uint8_t* r) {
  uint8_t v = r[FR_NMI_TILEMAP_JOB];
  if (!v || v <= 4) return 0;                                        // EAD3 BNE / EAD8-EB31 the style arms
  if (v & 0x08) { vmVramDma(0x7000, r + FV_TILEMAP_STAGE, 0x800); r[FR_NMI_TILEMAP_JOB] = (uint8_t)(v & ~0x08); return 0x08; }
  if (v & 0x10) { vmVramDma(0x7400, r + FV_TILEMAP_STAGE, 0x800); r[FR_NMI_TILEMAP_JOB] = (uint8_t)(v & ~0x10); return 0x10; }
  if (v & 0x20) {
    int va = r[FV_CAPTION_VRAM_ADDR] | (r[FV_CAPTION_VRAM_ADDR + 1] << 8), n = r[FV_CAPTION_UPLOAD_LEN] | (r[FV_CAPTION_UPLOAD_LEN + 1] << 8);   // EC77 LDX $0BE5 / EC97 LDX $0BE7
    vmVramDma(va, r + FV_TILEMAP_STAGE + 0x1000, n ? n : 0x10000);                      // (DAS = 0 moves 64 KB; 27EB never leaves it 0)
    r[FR_NMI_TILEMAP_JOB] = (uint8_t)(v & ~0x20); return 0x20;
  }
  return 0;
}

// 0x29/0x2A/0x2B/0x32/0x2C/0x2F (C0/3E84 / 3ED6 / 3EDE / 3EE2 / 3EE6 / 3F12) -- the staff roll's caption plane.
int CtVmCaptionFamily(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int ip, int idx, CtHRet* out) {
  int op = script[ip];
  CtHRet h; h.ip = ip; h.carry = 1; h.ok = 1;
  (void)rom; (void)romLen; (void)idx;
  switch (op) {
      case FOP_CAPTION_BEGIN: {
        // C0/3E84: arm the BG3 caption/credits plane, then point $0BE1 at record N of the ASCII table at $FD:A000.
        // Length 2, carry set. It calls C0/6E27 (the caption font: JSL $C3:0002, then C0/2DC8) and C0/75A0 (zero the
        // staging buffer). field_caption_plane.md.
        r[FR_LAYER_DETACHED] = (uint8_t)(r[FR_LAYER_DETACHED] | 0x04);         // 3E87 TSB -- test-and-set, not an assign
        r[FR_LAYER_MAP_BUILT] = (uint8_t)(r[FR_LAYER_MAP_BUILT] | 0x04);         // 3E8A TSB
        r[FV_LAYER_OWN_SPEED + 2] = 0x00;                                // 3E8D STZ, 8-bit: it does not touch $1D3A
        r[FV_LAYER_OWN_SPEED + 3] = 0x00;                                // 3E90 STZ -- a separate instruction
        // 3E93 JSR C0/6E27: the caption font, $FD:0000 -> $7F:5080, then DMA to VRAM $5000.
        r[WR_LZ_SRC_PTR] = 0x00; r[WR_LZ_SRC_PTR + 1] = 0x00;              // 6E2A STX $0300 (16-bit) -- source $FD:0000
        r[WR_LZ_DEST_PTR] = 0x80; r[WR_LZ_DEST_PTR + 1] = 0x50;              // 6E30 STX $0303 (16-bit) -- dest $7F:5080
        r[WR_LZ_SRC_PTR + 2] = 0xFD;                                // 6E35
        r[WR_LZ_DEST_PTR + 2] = 0x7F;                                // 6E3A
        {
          static uint8_t scr29[BANK_BYTES];
          int sz29 = (int)ct_lz_decompress_bounded(rom, (size_t)romLen, scr29,
                                                   sizeof scr29, (size_t)ROM_BANK_FD);
          r[BR_LZ_OUTPUT_LENGTH] = (uint8_t)sz29; r[BR_LZ_OUTPUT_LENGTH + 1] = (uint8_t)(sz29 >> 8);   // C3/0002's size report
          for (int q = 0; q < sz29 && 0x5080 + q < BANK_BYTES; q++)
            r[FV_BG3_CHARS_STAGE + q] = scr29[q];                   // $7F:5080 upward
        }
        // 6E27 ignores the size report: unlike the object loader (C0/466B) it does not advance $71, and the DMA
        // length is the literal $0400.
        r[FV_DMA_VRAM_ADDR] = 0x00; r[FV_DMA_VRAM_ADDR + 1] = 0x50;              // 6E44 STX $48 = $5000 (VRAM word address)
        r[FR_DMA_ABUS_ADDR] = 0x80; r[FR_DMA_ABUS_ADDR + 1] = 0x50;              // 6E49 STX $4B = $5080 (A-bus address)
        r[FR_DMA_ABUS_BANK] = 0x7F;                                // 6E4D STA $4D = A-bus bank
        r[FV_DMA_DMAP] = 0x01;                                // 6E51 STA $4A = DMAP7
        r[FR_DMA_COUNT] = 0x00; r[FR_DMA_COUNT + 1] = 0x04;              // 6E56 STX $4E = $0400 bytes
        // 6E58 JSR C0/2DC8 -- PPU and DMA registers only, no WRAM write: the $0400 bytes go to VRAM $5000 at once (the
        // BG3 characters, tiles 0-63 -- where C0/6DCF put the location's BG3 tileset), to the host's VRAM if it keeps one.
        vmVramDma(0x5000, r + FV_BG3_CHARS_STAGE, 0x400);
        // 3E96 JSR C0/75A0: clear the BG3 staging buffer $7E:C800-$7E:CFFF.
        vmFill75A0(r, rom, romLen);
        // 3E9C: the operand's bit 7 picks the mode, its low seven bits the record.
        int b29 = script[ip + 1];      // 3E9C LDA $7F2001,X
        r[FR_BG3_SIZE_REQUEST] = (uint8_t)((b29 & 0x80) ? 0x02 : 0x01);   // 3EA6 / 3EB1 -- the only difference
        r[TMP_CAPTION_RECORD] = (uint8_t)(b29 & 0x7F);   // 3EA2 / 3EAD: the clear arm stores the raw
        r[FV_SCRIPT_IP_SPILL] = (uint8_t)(ip + 1);                   //   byte, which already has bit 7 clear, so
        r[FV_SCRIPT_IP_SPILL + 1] = (uint8_t)((ip + 1) >> 8);            //   both arms leave b & $7F. 3EB4 (16-bit)
        // 3EB6: walk records until the counter reaches $D9. A record ends at the first byte with bit 7 set, and the
        // INX at 3ECA steps past it, so X lands on the next record's start. Operand 0 exits before the first compare
        // with X = 0.
        int x29 = 0;                                     // 3EB6 LDX #0000
        r[TMP_CAPTION_COUNT] = 0x00;                     // 3EB9 STZ $DD
        while ((r[TMP_CAPTION_RECORD] & 0xFF) != (r[TMP_CAPTION_COUNT] & 0xFF) && ROM_CAPTION_TEXT + x29 < romLen) {   // 3EBB/3EBD/3EBF CMP / BEQ (no ROM: no table)
          int by29 = (ROM_CAPTION_TEXT + x29 < romLen) ? MR(ROM_CAPTION_TEXT + x29) : 0;   // 3EC1
          x29 = (x29 + 1) & 0xFFFF;                                  // 3EC7 or 3ECA -- both INX
          if (by29 & 0x80) r[TMP_CAPTION_COUNT] = (uint8_t)(r[TMP_CAPTION_COUNT] + 1);   // 3ECB INC $DD, 8-bit
        }
        r[FV_CAPTION_CURSOR] = (uint8_t)x29; r[FV_CAPTION_CURSOR + 1] = (uint8_t)(x29 >> 8);   // 3ECF STX $0BE1 (16-bit)
        // The loop exits only through a taken BEQ (CMP sets carry on equality) and nothing after it touches carry,
        // so carry is set on every path, operand 0 included.
        h.ip = (ip + 2) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 3ED2 LDX $C7 / 3ED4 INX
      }
      case FOP_CAPTION_CLEAR_PAGE_0: case FOP_CAPTION_CLEAR_PAGE_1: case FOP_CAPTION_WRITE:
        // C0/3ED6 (0x2A) / 3EDE (0x2B) / 3EE2 (0x32): set bit $04 / $08 / $10 of $0154 (3ED8 TSB $54). One-byte ops; the
        // tail exits CLC (yield). Op 0xDA tests bit 0 of the same latch. events.md.
        r[FR_SCRIPT_REQUEST_FLAGS] = (uint8_t)(r[FR_SCRIPT_REQUEST_FLAGS] | (op == FOP_CAPTION_CLEAR_PAGE_0 ? 0x04 : op == FOP_CAPTION_CLEAR_PAGE_1 ? 0x08 : 0x10));   // 3ED8
        h.ip = (ip + 1) & 0xFFFF; h.carry = 0; h.ok = 1; break;        // 3EDA TYX / INX / CLC
      case FOP_SET_BG3_SCROLL: {
        // C0/3EE6: clear three scroll/window bytes, then store two operands shifted left by three. The STZs run with
        // A 8-bit (one byte each); STA $1D8F / STA $1D91 are 16-bit (REP #20 at 3EF7). $1D92 is written twice: by the
        // STZ at 3EEC and as the high half of 3F0A's store, which wins.
        r[FR_SCROLL_FRAC + 4] = 0x00;                                   // 3EE6 STZ (8-bit)
        r[FR_SCROLL_FRAC + 5] = 0x00;                                   // 3EE9
        r[BR_FIELD_SCROLL_COUNTERS + 11] = 0x00;                                   // 3EEC
        int v1 = (script[ip + 1] * 8) & 0xFFFF;    // 3EF3 / 3EF9 ASL x3
        r[BR_FIELD_SCROLL_COUNTERS + 8] = (uint8_t)v1; r[BR_FIELD_SCROLL_COUNTERS + 9] = (uint8_t)(v1 >> 8);     // 3EFC STA $1D8F (16-bit)
        // 3F00's LDA is 16-bit (two script bytes) but 3F04 AND #00FF drops the upper one: the operand is one byte.
        int v2 = (script[ip + 2] * 8) & 0xFFFF;    // 3F00 / 3F07 ASL x3
        r[BR_FIELD_SCROLL_COUNTERS + 10] = (uint8_t)v2; r[BR_FIELD_SCROLL_COUNTERS + 11] = (uint8_t)(v2 >> 8);     // 3F0A STA $1D91 (16-bit)
        h.ip = (ip + 3) & 0xFFFF; h.carry = 0; h.ok = 1; break;      // 3F0F INX / CLC
      }
      case FOP_CAPTION_SET_POSITION:
        // C0/3F12: two operand bytes into $0BE3/$0BE4 (the caption column and row, see vm27EB). Branchless, ip+3,
        // SEC.
        r[FV_CAPTION_COLUMN] = script[ip + 1];       // 3F14 / 3F18
        r[FV_CAPTION_ROW] = script[ip + 2];       // 3F1C / 3F20
        h.ip = (ip + 3) & 0xFFFF; h.carry = 1; h.ok = 1; break;      // 3F23 INX / SEC
      default: return 0;
  }
  *out = h;
  return 1;
}
