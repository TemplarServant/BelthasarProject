// menu_tilebuf.c - the menu's tilemap buffers as the port keeps them (menu_tilebuf.h).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "rom_tables.h"
#include "field_vm.h"
#include "move.h"
#include "tileanim.h"
#include "objslot.h"
#include "battle.h"
#include "vram_image.h"
#include "romview.h"
#include "menu_tilebuf.h"
#include "menu_ram.h"

// The menu's tilemap buffers ($7E:3E00-$4DFF BG2, $7E:4E00-$5DFF BG3) as C2's writers leave them, byte by byte with a
// known flag, and the four records that carry them into the field's second halves: C2:FBF8 ($6000 <- $7E:3E00), FC06
// ($6400 <- $4600), FC45 ($6F40 <- $5C80), FC3E ($6F80 <- $5D00), drained by the menu's NMI (C2/8663) last-queued first
// (mbDrain). Writers the model does not follow poison (mbPoison); BG3 rows 0-31 ($7E:4E00-$55FF) are never known.
// disasm/notes/field_bg_tilemap.md.
#define MB_LO MR_BG2_MAP_BUF
#define MB_N  0x2000
#define BG2_CELL(row, col) (MR_BG2_MAP_BUF + 64 * (row) + 2 * (col))
#define BG3_CELL(row, col) (MR_BG3_MAP_BUF + 64 * (row) + 2 * (col))
enum { MB_VRAM_BG2 = 0x6000, MB_VRAM_BG3 = 0x6800 };             // the maps' VRAM words, 32 a row
static uint8_t g_mb[MB_N], g_mbK[MB_N];
int g_mbOn;                                               // the X path's menu (mode 1, the ribbon) is modelled
static uint16_t g_mbQ[32]; static int g_mbQn;
static int g_mbD24, g_mbD25, g_mbDAB;                            // C2/A71E / A85C's $0D24 / $0D25 / $0DAB
static int g_mbStale59;                                          // mbListClose's row 59 (below)
static int mbTrace(void) { static int t = -1; if (t < 0) t = getenv("CT_MENUBUF_TRACE") ? 1 : 0; return t; }
static int mbKnowable(int a) { return a < BG3_CELL(0, 0) || a >= BG3_CELL(32, 0); }  // (BG3 rows 0-31: the coverage boundary above)
static int mbGet(int a, int* k) {
  if (a < MB_LO || a >= MB_LO + MB_N) { *k = 0; return 0; }
  *k = g_mbK[a - MB_LO]; return g_mb[a - MB_LO];
}
static void mbPut(int a, int v, int k) {
  if (a < MB_LO || a >= MB_LO + MB_N) return;                    // (BG1 and the rest: not kept)
  g_mb[a - MB_LO] = (uint8_t)v; g_mbK[a - MB_LO] = (uint8_t)(k && mbKnowable(a));
}
static int mbGetW(int a, int* k) { int k0, k1; int v = mbGet(a, &k0) | (mbGet(a + 1, &k1) << 8); *k = k0 && k1; return v; }
static void mbPutW(int a, int v, int k) { mbPut(a, v & 0xFF, k); mbPut(a + 1, (v >> 8) & 0xFF, k); }
static void mbForget(int lo, int hi) { for (int a = lo; a < hi; a++) { int k; mbPut(a, mbGet(a, &k), 0); } }   // bytes [lo, hi)
static void mbMvn(int src, int dst, int n) {                     // `MVN $7E,$7E`: n bytes, forward, one at a time
  for (int i = 0; i < n; i++) { int k; int v = mbGet(src + i, &k); mbPut(dst + i, v, k); }
}
void mbPoison(const char* why);
static void mbQueue(uint16_t rec) {                              // C2/8385 (only the four records above are kept)
  if (rec != 0xFBF8 && rec != 0xFC06 && rec != 0xFC45 && rec != 0xFC3E) return;
  if (g_mbQn + 1 < (int)(sizeof g_mbQ / sizeof g_mbQ[0])) g_mbQ[g_mbQn++] = rec;
  else { g_mbQn = 0; mbPoison("queue wrap"); }                   // C2/8395 `ADC #08` on the 8-bit $0D11: the 32nd
}                                                                 // record wraps it to 0 and C2/8663 drains nothing
// (The count is of the four kept records only. The followed routines queue at most five records a frame in all --
// a byte scan of C2/9A00-A9FF for `LDX #rec / JSR|JMP C2/8385`: 35 sites, a handful in any one frame -- so the
// wrap is a guard; every routine not followed poisons before its records matter.)
static void mbUpload(int vram, int src, int words) {
  for (int i = 0; i < words; i++) {
    int k; int v = mbGetW(src + 2 * i, &k);
    g_fieldVram[vram + i] = k ? (uint16_t)v : 0; g_ringKnown[vram + i - MB_VRAM_BG2] = (uint8_t)k;
  }
}
void mbDrain(void) {                                      // C2/8663 from the menu's NMI: last queued first
  for (int i = g_mbQn - 1; i >= 0; i--)
    switch (g_mbQ[i]) {
      case 0xFBF8: mbUpload(MB_VRAM_BG2 + 32 * 32, BG2_CELL(32, 0), 0x400); break;
      case 0xFC06: mbUpload(MB_VRAM_BG2 + 32 * 32, BG2_CELL(32, 0), 0x400); break;
      case 0xFC45: mbUpload(MB_VRAM_BG3 + 32 * 58, BG3_CELL(58, 0), 0x80); break;
      case 0xFC3E: mbUpload(MB_VRAM_BG3 + 32 * 60, BG3_CELL(60, 0), 0x80); break;
    }
  if (g_mbStale59) {                                             // (mbListClose: the descent's last FC45, row 59 cells 1-12)
    for (int a = BG3_CELL(59, 1); a < BG3_CELL(59, 13); a += 2) g_ringKnown[MB_VRAM_BG3 + 32 * 58 + (a - BG3_CELL(58, 0)) / 2 - MB_VRAM_BG2] = 0;
    g_mbStale59 = 0;
  }
  g_mbQn = 0;
}
// CT_MENUBUF_DUMP=<f>,<f>..:<prefix>: the model's bytes ($7E:3E00-$5DFF) then their known flags, at the start of
// each menu frame named (after the drain), to <prefix><f>.bin. Parsed once.
void mbDumpAt(int frameNo) {
  static int parsed, nf, fr[64]; static char pre[512];
  if (!parsed) {
    parsed = 1;
    const char* e = getenv("CT_MENUBUF_DUMP"); const char* c = e ? strchr(e, ':') : NULL;
    if (!c) return;
    snprintf(pre, sizeof pre, "%s", c + 1);
    for (const char* q = e; q < c && nf < 64; ) {
      fr[nf++] = atoi(q);
      while (q < c && *q != ',') q++;
      if (q < c) q++;
    }
  }
  for (int i = 0; i < nf; i++)
    if (fr[i] == frameNo) {
      char nm[600]; snprintf(nm, sizeof nm, "%s%d.bin", pre, frameNo);
      FILE* df = fopen(nm, "wb");
      if (df) { fwrite(g_mb, 1, sizeof g_mb, df); fwrite(g_mbK, 1, sizeof g_mbK, df); fclose(df); }
    }
}
// A writer the model does not follow: nothing in the buffers is known from here, nor the second-half words its
// records may queue: $6400-$67FF (FBF8's second half, FC06) and $6F40-$6FFF (FC45, FC3E, FC37). $6E00-$6F3F (FC4C)
// and $6B40-$6DFF (FC14) are forgotten by their own screens. field_bg_tilemap.md, "Source notes".
static void mbForgetRecordSpans(void) {
  for (int a = 0x6400; a <= 0x67FF; a++) g_ringKnown[a - 0x6000] = 0;
  for (int a = 0x6F40; a <= 0x6FFF; a++)
    if (!((a & 0x1F) == 0x1F && a >= 0x6F5F && a <= 0x6F9F)) g_ringKnown[a - 0x6000] = 0;
}                                                                 // (but the last column of rows 26-28: fieldRingMenuOpen's
                                                                  //  census -- C2/9819's 0000, which no screen draws)
void mbPoison(const char* why) {
  if (!g_mbOn) return;
  memset(g_mbK, 0, sizeof g_mbK);
  for (int a = BG3_CELL(58, 31); a <= BG3_CELL(60, 31); a += 0x40) { mbPutW(a, 0, 1); }  // (fieldRingMenuOpen's census: C2/9819's 0000,
  mbForgetRecordSpans();                                          //  which no screen draws -- FC45 / FC3E carry it)
  if (mbTrace()) printf("menubuf: poisoned (%s)\n", why);
}
void mbClose(void) { g_mbOn = 0; g_mbQn = 0; g_mbStale59 = 0; }            // the menu's close: nothing is followed past it
void mbOpen(int on) {                                     // C2/968D's tail: C2/9819 zero-fills $7E:2E00-$6DFF
  g_mbOn = on; g_mbQn = 0; g_mbStale59 = 0;
  memset(g_mb, 0, sizeof g_mb);
  for (int a = MB_LO; a < MB_LO + MB_N; a++) g_mbK[a - MB_LO] = (uint8_t)mbKnowable(a);
}
// C2/ED31's op 04 cells (menu_save.c's C2/EDF6 + C2/EE7F), at C2/ED90's address of the window's corner.
int CtMenuWindowOp04(const uint8_t* rom, long romLen, const uint8_t* a, int d8C,
                     void (*put)(void* ctx, int c, int r, uint16_t v), void* ctx);
static void mbWinPut(void* ctx, int c, int r, uint16_t v) { mbPutW(*(const int*)ctx + 64 * r + 2 * c, v, 1); }
static int mbAt(int base, int x, int y) { return base + y * 64 + (x & 0x1F) * 2; }   // C2/ED90
// The bytes op 06's string can write, [*lo, *hi): C2/EF48 points Y at $FF:(word $FF:C457[2 x idx]), C2/EF7E walks the
// codes (C2:EFD4). Returns 0 for what it cannot bound (05, 0B, 0C, a substring in RAM, an 08 of 0 = 65536): the
// caller poisons. The codes one by one: field_bg_tilemap.md, "Source notes".
typedef struct { const uint8_t* rom; long rl; int base, x, line, c87, c88, lo, hi, steps; } MbStr;
static void mbStrSpan(MbStr* s, int a, int b) { if (a < s->lo) s->lo = a; if (b > s->hi) s->hi = b; }
static int mbStrWalk(MbStr* s, long p, int depth) {            // 1 = parsed to its end; 2 = $87 ran out; 0 = unbounded
  if (depth > 4) return 0;
  for (;;) {
    if (++s->steps > 4096) return 0;
    int c = CtRomByte(s->rom, s->rl, p);
    if (c == 0) return 1;
    p++;
    if (c >= 0x10) {
      if (c == 0xFF && !(s->c88 & 0x80)) mbStrSpan(s, s->x - 0x40, s->x - 0x3E);
      mbStrSpan(s, s->x, s->x + 2); s->x += 2;
      s->c87 = (s->c87 - 1) & 0xFF;
      if (!s->c87) return 2;
      continue;
    }
    int w = CtRomByte(s->rom, s->rl, p) | (CtRomByte(s->rom, s->rl, p + 1) << 8);
    switch (c) {
      case 0x01: s->line += (s->c88 & 0x80) ? 0x40 : 0x80; s->x = s->line; break;
      case 0x02: s->line = s->x = (s->base + w) & 0xFFFF; p += 2; break;
      case 0x03: { int n = ((CtRomByte(s->rom, s->rl, p + 2) ^ 0x80) >> 4) & 7, cells = n + 1;
                   mbStrSpan(s, s->x, s->x + 2 * cells); s->x += 2 * cells; p += 4; break; }
      case 0x04: { int bank = CtRomByte(s->rom, s->rl, p + 2);
                   if (bank < 0xC0) return 0;
                   int r = mbStrWalk(s, ((long)(bank - 0xC0) << 16) | w, depth + 1);
                   if (!r) return 0;
                   p += 3; break; }
      case 0x06: p += 2; break;
      case 0x07: mbStrSpan(s, s->x, s->x + 2); s->x += 2; s->c87 = (s->c87 - 1) & 0xFF; p += 2; break;
      case 0x08: { int n = CtRomByte(s->rom, s->rl, p); p += 1;
                   if (!n) return 0;
                   for (int i = 0; i < n; i++) {
                     if (!(s->c88 & 0x80)) mbStrSpan(s, s->x - 0x40, s->x - 0x3E);
                     mbStrSpan(s, s->x, s->x + 2); s->x += 2;
                   }
                   break; }
      case 0x09: s->c88 = CtRomByte(s->rom, s->rl, p); p += 1; break;
      case 0x0A: p += 1; break;
      case 0x0D: case 0x0E: case 0x0F: break;
      default: return 0;                                          // 05 (C2/F036), 0B (C2/F0C1), 0C (C2/F0D1)
    }
  }
}
static int mbStringReach(const uint8_t* rom, long rl, int base, int at, int idx, int f5F, int* lo, int* hi) {
  MbStr s; memset(&s, 0, sizeof s);
  s.rom = rom; s.rl = rl; s.base = base; s.x = s.line = at; s.c87 = f5F & 0x7F; s.c88 = f5F; s.lo = 0x10000; s.hi = -1;
  long sp = ROM_BANK_FF + (CtRomByte(rom, rl, ROM_MENU_STRING_PTRS + 2L * idx) | (CtRomByte(rom, rl, ROM_MENU_STRING_PTRS + 1 + 2L * idx) << 8));
  if (!mbStrWalk(&s, sp, 0)) return 0;
  *lo = s.lo; *hi = s.hi;
  return 1;
}
// C2/ED31: the program at $FF:prog -- an op byte, then $FF:BD18[op] + 1 operand bytes MVN'd to $5B, until a byte with
// bit 7; the handlers by C2:ED59. $61 is the base op 08 (C2/F332) sets; op 0C (C2/F337) points it at $9000+ (the HDMA
// tables: not kept).
void mbProgram(const uint8_t* s7, int prog) {
  if (!g_mbOn) return;
  long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
  long p = ROM_BANK_FF + prog;
  int base = -1;
  if (!rom || CtRomByte(rom, rl, p) != 0x08) { mbPoison("program not readable"); return; }
  int ended = 0;
  for (int n = 0; n < 64; n++) {
    int op = CtRomByte(rom, rl, p);
    if (op & 0x80) { ended = 1; break; }
    if ((op & 1) || op > 0x14) { mbPoison("program op"); return; }
    int len = CtRomByte(rom, rl, ROM_MENU_PROGRAM_LENS + op) + 1;
    uint8_t g[8] = { 0 };
    for (int i = 0; i < len && i < 8; i++) g[i] = (uint8_t)CtRomByte(rom, rl, p + 1 + i);
    p += 1 + len;
    if (op == 0x08) { base = g[0] | (g[1] << 8); continue; }      // C2/F332 `LDX $5B / STX $61`
    if (op == 0x0C) { base = 0x9000 + ((g[0] & 0xF0) << 3); continue; }   // C2/F34F-F35A (the HDMA records, $9000+)
    if (base < 0) { mbPoison("program base"); return; }
    switch (op) {
      case 0x00: {                                                // C2/ED77: the word at $61, MVN'd on: $5B bytes
        int cnt = g[0] | (g[1] << 8), w = g[2] | (g[3] << 8);
        if (cnt < 3) { mbPoison("fill count"); return; }
        mbPutW(base, w, 1); mbMvn(base, base + 2, cnt - 2);
        break; }
      case 0x02: {                                                // C2/EF05: h rows of 2w bytes, $40 apart
        int src = mbAt(base, g[0], g[1]), dst = mbAt(base, g[2], g[3]), w = g[4], h = g[5];
        if (!w || !h) { mbPoison("copy size 0"); return; }        // (`ASL / DEC` and `DEC $8C`, 16-bit: 65536)
        for (int r = 0; r < h; r++) mbMvn(src + 64 * r, dst + 64 * r, 2 * w);
        break; }
      case 0x04: {                                                // C2/EDAA: a window
        int at = mbAt(base, g[2], g[3]);
        if (!CtMenuWindowOp04(rom, rl, g, s7[MR_CFG_WORK + 6], mbWinPut, &at)) { mbPoison("window"); return; }
        break; }
      case 0x06: {                                                // C2/EF48: a string (C2/EF7E's codes) at (x, y): its
        int lo = 0, hi = 0;                                       //   cells are not followed -- one that can reach the
        if (!mbStringReach(rom, rl, base, mbAt(base, g[2], g[3]), g[0] | (g[1] << 8), g[4], &lo, &hi)
            || (lo < MB_LO + MB_N && hi > MB_LO)) { mbPoison("op06 string"); return; }   //   kept buffers poisons
        break; }
      case 0x0A: case 0x0E:                                       // C2/F364: n bytes (0 = 256) at $FF:<op+1>, `MVN $7E,$FF` to $61
        mbForget(base, base + 0x100);
        break;
      case 0x12: case 0x14:                                       // C2/EDB0 / C2/EDB6: a window's frame / inside
        for (int r = 0; r < (g[5] & 0x3F); r++) mbForget(mbAt(base, g[2], g[3]) + 64 * r, mbAt(base, g[2], g[3]) + 64 * r + 2 * (g[4] & 0x1F));
        break;
      default: mbPoison("program op 10"); return;                // C2/F378 (the Form screen's)
    }
  }
  if (!ended) { mbPoison("op cap"); return; }                    // (the program's end not reached: not followed)
  if (mbTrace()) printf("menubuf: program $FF:%04X\n", prog);
}
// C2/9AAD, the ribbon's base (C2/9A10, once a visit): BG3's box at $5780 / $57C0-$58BF / $58C0 and BG2's marble
// (1FA0 1FA1 / 1FA2 1FA3 over rows 0-1, then rows 0-1 copied down to row 31), then FBF8.
void mbMarble(void) {
  if (!g_mbOn) return;
  mbPutW(BG3_CELL(38, 0), 0x3FA4, 1); mbPutW(BG3_CELL(38, 1), 0x3FA5, 1); mbMvn(BG3_CELL(38, 1), BG3_CELL(38, 2), 0x1A); mbPutW(BG3_CELL(38, 15), 0x3FA6, 1);
  mbPutW(BG3_CELL(39, 0), 0x3FA7, 1); mbPutW(BG3_CELL(39, 1), 0x3FAC, 1); mbMvn(BG3_CELL(39, 1), BG3_CELL(39, 2), 0x1A); mbPutW(BG3_CELL(39, 15), 0x3FA8, 1);
  mbPutW(BG3_CELL(43, 0), 0x3FA9, 1); mbPutW(BG3_CELL(43, 1), 0x3FAA, 1); mbMvn(BG3_CELL(43, 1), BG3_CELL(43, 2), 0x1A); mbPutW(BG3_CELL(43, 15), 0x3FAB, 1);
  mbMvn(BG3_CELL(39, 0), BG3_CELL(40, 0), 0xC0);
  mbPutW(BG2_CELL(0, 0), 0x1FA0, 1); mbPutW(BG2_CELL(0, 1), 0x1FA1, 1); mbPutW(BG2_CELL(1, 0), 0x1FA2, 1); mbPutW(BG2_CELL(1, 1), 0x1FA3, 1);
  mbMvn(BG2_CELL(0, 0), BG2_CELL(0, 2), 0x3C); mbMvn(BG2_CELL(1, 0), BG2_CELL(1, 2), 0x3C); mbMvn(BG2_CELL(0, 0), BG2_CELL(2, 0), 0x780);
  mbQueue(0xFBF8);
  if (mbTrace()) printf("menubuf: C2/9AAD\n");
}
// C2/9E76: three panels of six rows (BG1 $2E84 + k x $180, then BG2 + $1000), twelve cells each: C2/ECC2 keeps the
// high byte's low nibble and ORs 00 for the panel $0412 names, 10 for the others.
void mbTone(int r0412) {
  if (!g_mbOn) return;
  for (int k = 0; k < 3; k++)
    for (int r = 0; r < 6; r++)
      for (int c = 0; c < 12; c++) {
        int a = BG2_CELL(2, 2) + k * 0x180 + r * 0x40 + 2 * c + 1, kn; int hi = mbGet(a, &kn);
        if (kn) mbPut(a, (hi & 0x0F) | (k == r0412 ? 0x00 : 0x10), 1);
      }
}
static void mbRow(int at, int v, int k) { mbPutW(at, v, k); mbMvn(at, at + 2, 0x16); }   // `STA / MVN #15`: 12 cells
// The ribbon's tab builder C2/9B54 `JSR ($9B65,X)` by $0411 (A051 AD50 B8DA C2FF C9E5 D065), then C2/9B8F's program
// $FF:BD2E (the hover box: BG2 (8,12) 16x6 kept at row 96, the box of rows 102-107 drawn there). Only the Equip tab's
// C2/A051 is modelled: its first part (to C2/A0AC's yield) here, its tail (C2/A0DC's dim, 9B8F) at mbTabEnd.
void mbTabStart(const uint8_t* s7, int tab) {
  if (!g_mbOn) return;
  if (tab != 0) { mbPoison("tab builder"); return; }
  mbProgram(s7, 0xBD74);                                          // 2A07F
  mbRow(BG3_CELL(61, 1), 0x61FF, 1);  // 2A085-2A094: BG3 row 61, cells 1-12
  mbRow(BG3_CELL(63, 1), 0xFFFF, 1);  // 2A097-2A0A3: row 63 (A = FFFF after the MVN)
  mbQueue(0xFC3E);                                                // 2A0A6
}
void mbTabEnd(const uint8_t* s7, int tab) {
  if (!g_mbOn) return;
  if (tab == 0) {                                                 // 2A0DC JSR C2/9E76 with 2A06E-2A07A's $0412
    int r = s7[MR_EQUIP_MEMBER_ROW]; if (r >= s7[MR_ACTIVE_MEMBER_COUNT]) r = (s7[MR_ACTIVE_MEMBER_COUNT] - 1) & 0xFF;
    mbTone(r);
  }
  mbProgram(s7, 0xBD2E);                                          // 29B92
}
static void mbRowStep(int at, int d) {                           // C2/A7B7 / A970: ((v + d) & 1FF) | 6000, 12 cells
  int k; int v = mbGetW(at, &k);
  mbRow(at, (((v + d) & 0x1FF) | 0x6000), k);
}
// C2/9C4C's C2/A71E: $FF:BE26, FBEA / FC06, BG3 row 59 = 606F, $0DAB = 0, $0D25 = 8 x (3 - $0412); then a step a frame
// (2A785: yield, FC45, C2/A7B7) for 24 frames, $0DAB = 6 from step $0D25 on; C2/A321 after the 24th, the same frame.
void mbEquipOpen(const uint8_t* s7) {
  if (!g_mbOn) return;
  mbProgram(s7, 0xBE26);
  mbQueue(0xFC06);                                                // 2A73F (FBEA before it: BG1)
  mbRow(BG3_CELL(59, 1), 0x606F, 1);  // 2A745
  g_mbDAB = 0; g_mbD24 = 0; g_mbD25 = (8 * (3 - s7[MR_EQUIP_MEMBER_ROW])) & 0xFF;
}
void mbEquipStep(const uint8_t* s7, int last) {
  if (!g_mbOn) return;
  mbQueue(0xFC45);                                                // 2A78B
  mbRowStep(BG3_CELL(59, 1), 6); mbRowStep(BG3_CELL(61, 1), g_mbDAB);  // C2/A7B7
  g_mbD24++;
  if (g_mbD24 >= g_mbD25 && !g_mbDAB) g_mbDAB = 6;                // 2A7A4-2A7AB
  if (last) {                                                     // C2/A321
    mbProgram(s7, 0xBE6D);
    mbRow(BG3_CELL(59, 1), 0x40FF, 1);  // 2A341
    mbQueue(0xFC45);                                              // 2A37E
  }
}
// C2/9C98's C2/A85C: a yield, then $FF:BE5B (the build); a yield, then the setup -- BG3 rows 61-62 zeroed, C2/9E76,
// row 59 = 60FF, row 61 = 6000 | ((48 x $0412 - 1) & 1FF), FC45, $0D25 = 18 ($0412 = 0) or 8 x $0412 with $0DAB = 6 --
// then 24 steps (yield, FC45, C2/A970), $0DAB = 0 from step $0D25 on; C2/A2CD after the 24th, the same frame:
// $FF:BDEF, row 61 = 61FF, C2/9E76.
void mbEquipCloseBuild(const uint8_t* s7) { if (g_mbOn) mbProgram(s7, 0xBE5B); }
void mbEquipCloseSetup(const uint8_t* s7) {
  if (!g_mbOn) return;
  int r = s7[MR_EQUIP_MEMBER_ROW];
  mbPutW(BG3_CELL(61, 0), 0, 1); mbMvn(BG3_CELL(61, 0), BG3_CELL(61, 1), 0x7E);  // 2A892
  mbTone(r);                                                      // 2A8A1
  mbRow(BG3_CELL(59, 1), 0x60FF, 1);  // 2A8C2
  mbRow(BG3_CELL(61, 1), ((48 * r - 1) & 0x1FF) | 0x6000, 1);  // 2A8D4-2A8F4
  mbQueue(0xFC45);                                                // 2A8F8
  g_mbDAB = 0; g_mbD24 = 0;
  if (!r) g_mbD25 = 0x18; else { g_mbD25 = (8 * r) & 0xFF; g_mbDAB = 6; }
}
void mbEquipCloseStep(const uint8_t* s7, int last) {
  if (!g_mbOn) return;
  mbQueue(0xFC45);                                                // 2A94B
  mbRowStep(BG3_CELL(59, 1), -6); mbRowStep(BG3_CELL(61, 1), -g_mbDAB);  // C2/A970
  g_mbD24++;
  if (g_mbD24 >= g_mbD25) g_mbDAB = 0;                            // 2A964
  if (last) {                                                     // C2/A2CD
    mbProgram(s7, 0xBDEF);
    mbRow(BG3_CELL(61, 1), 0x61FF, 1);  // 2A304
    mbTone(s7[MR_EQUIP_MEMBER_ROW]);                                           // 2A316
  }
}
// The gear list: C2/A41A -> C2/A4AF ($FF:BEA4, row 59 = 60FF, then C2/A518's climb, which rewrites row 59 cells 1-12
// and row 61 cells 1-28 a frame and queues FC45), then $FF:BEEC; its way out C2/A64D -> C2/A697 ($FF:BEBD, then
// C2/A518's descent) and row 59 = 40FF. C2/A518's words are not followed: those cells are not known until C2/A85C
// rewrites them (the gear panel's only way back to the members).
static void mbListMoves(void) { mbForget(BG3_CELL(59, 1), BG3_CELL(59, 13)); mbForget(BG3_CELL(61, 1), BG3_CELL(61, 29)); mbQueue(0xFC45); }
void mbListOpen(const uint8_t* s7) {
  if (!g_mbOn) return;
  mbProgram(s7, 0xBEA4); mbRow(BG3_CELL(59, 1), 0x60FF, 1); mbListMoves(); mbProgram(s7, 0xBEEC);
}
// The way out, C2/A64D (A22F / A216 / A3E2, C2/821E's yield, C2/A697's descent, C2/A45D's FC1B, C2/A66A-A679 row 59 =
// 40FF), collapsed onto the press frame: the cells the descent moves (mbListMoves) are forgotten, its FC45 and row
// 59's 40FF land with the first drain (g_mbStale59 keeps that upload's row 59 not known). field_bg_tilemap.md.
void mbListClose(const uint8_t* s7) {
  if (!g_mbOn) return;
  mbProgram(s7, 0xBEBD); mbListMoves();
  mbRow(BG3_CELL(59, 1), 0x40FF, 1);  // C2/A66A `LDA #40FF / STA $5CC2`, C2/A670-A679's MVN
  g_mbStale59 = 1;
}
