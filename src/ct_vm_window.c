// ct_vm_window.c -- the field's window effects: the wipe, the iris, the colour-window and fixed circles, the quad window, out of ct_vm.c (D8).
#include <stdio.h>
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>   // offsetof: the CtWram layout assert
#include <stdlib.h>
#include <math.h>
#include "move.h"
#include "seq_xlat.h"      // CtXlatWipeCall: the window wipe C3/01E4 translated
#include "ct_vm.h"
#include "field_vm.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "hdma_table.h"     // FD/C2C1, the field's HDMA table builder (CtHdmaTableBuild)
#include "rom_verify.h"
#include "objslot.h"       // FD/E39C, the palette-effect records op 0x88 arms (the battle's body)
#include "lz.h"
#include "field_cost.h"     // ct_vm_op_cycles: the load's object pass, op by op
#include "tables/ct_regroup.h"          // baked ROM battle-RETURN regroup script templates (tools/_gen_regroup.py)
#include "wipe.h"                     // CtWipeRoutine: the window wipe C3/01E4 and its seed C3/02DD, native
#define CTPI 3.14159265358979323846
#include "ct_vm_priv.h"
#include "ct_vm_window.h"
#include "field_ram.h"
#include "world_ram.h"
#include "battle_ram.h"   // BR_FIELD_SCROLL_COUNTERS
#include "bank7f_ram.h"

// The request each of the two buffers was built from ($7F:17C8, set A's, and $7F:1AC8, set B's), for the picture: the rows
// alone do not say it, and the cells of the request ($0350-$0354, $0360-$0367) hold one, the last. Not the game's state: nothing here reads it, and no .state
// holds it. It answers for a buffer only while the buffer holds, byte for byte, what that request left there: after the wipe,
// a direct store or another WRAM (a location, a .state) there is no shape until C0/21E1 builds one.
enum { WIN1_BYTES = 0x1C0 };                                                 // 224 lines, C3/01C6's fill
enum { WIN1_CIRCLE = 1, WIN1_QUAD = 2 };
static struct { uint8_t what, cx, cy, r, arg, corner[8], left[WIN1_BYTES]; uint16_t foot; } gWin1Ask[2];
static const uint16_t kWin1Buf[2] = { 0x17C8, 0x1AC8 };

CtWipeStory g_fieldWipeStory;             // the field's wipe as it was stepped, for the picture (wipe.h)

// ---- Window wipe: op 0xFF 0x92-0x95 (C0/405D, C0/40EF, C0/40B3, C0/4145) arm $0350 / $0139 = 3 and park until C3/01E4
//      clears $0350: move.c's CtVmScreenModeFamily. field_window_wipe.md.
// C0/00B1 JSR C0/21E1, entry 3 = C0/22D8, once per frame before the object pass: while $0350 is set it arms the
// window shadows, steps C3/01E4 (wipe.c CtWipeRoutine, seeded on the virtual beam) and holds `$19 = 0F`; after, with
// $013C < 2, it clears them (C0/2307). field_window_wipe.md.
void ctWipeFrame(CtScene* sc) {
  Mem* m = sc->mem;
  if (r8(m, WRAM_AT(FR_WINDOW_FX_STATE)) != 3) return;
  if (r8(m, WRAM_AT(FV_WIPE_MODE))) {
    w8(m, WRAM_AT(FV_TMW_SHADOW), 0x17); w8(m, WRAM_AT(FV_TSW_SHADOW), 0x17);  // 22DD
    w8(m, WRAM_AT(FR_W12SEL_SHADOW), 0x88); w8(m, WRAM_AT(FR_W34SEL_SHADOW), 0x88);
    w8(m, WRAM_AT(FR_WOBJSEL_SHADOW), 0x88);
    w8(m, WRAM_AT(FR_WH2_SHADOW), 0x00); w8(m, WRAM_AT(FR_WH3_SHADOW), 0xFF);
    // JSL C3/000E -> C3/01E4 (wipe.c CtWipeRoutine): the first call's fill, every call's step through $C0:FE00 with
    // C3/02DD's seed, the tables at $7F:17C8 / $7F:18A8, $51's count and $50's clear on the 32nd call, $0386's update.
    // The registers it reads: X = 0004 (C0/21EA `DEC A / ASL A / TAX` of state 3) and the data bank 00 (--wipedump).
    if (!gAheadSpec) CtWipeStoryStands(&g_fieldWipeStory, (const uint8_t*)m);
    int xr = (gAheadSpec ? CtWipePeek : CtWipeRoutine)(gRomImg, gRomImgLen, m->s, CT_WIPE_FIELD_X, CT_WIPE_FIELD_DB);
    if (!gAheadSpec && !xr) CtWipeStoryStep(&g_fieldWipeStory, (const uint8_t*)m);
    if (xr) {
      // No ROM (a harness without one): the routine cannot run. The count the op waits on is kept so the flow
      // completes; the tables are not stepped. Reported once.
      static int said = 0;
      if (!said) { said = 1; printf("wipe: C3/01E4 not run (%s, r=%d) -- the count is kept, the tables are not stepped%s", gRomImg ? "a bank it cannot address" : "no ROM image", xr, "\n"); }
      int mode = r8(m, WRAM_AT(FV_WIPE_MODE)), stp = r8(m, WRAM_AT(FV_WIPE_STEP));
      if (stp == 0) {                                                 // 01FA: the fill, 00 (mode 1) or FF (mode 2)
        uint32_t base = ((uint32_t)(r8(m, WRAM_AT(FV_WIPE_TABLE_PTR)) | (r8(m, WRAM_AT(FV_WIPE_TABLE_PTR + 1)) << 8)) + 0x01C0) & 0xFFFF;
        uint32_t bank = (r8(m, WRAM_AT(FV_WIPE_TABLE_PTR + 2)) & 1) ? 0x7F0000 : 0x7E0000;  // 0211 LDA $54 / LSR / BCC
        for (uint32_t i = 0; i < 0xE0; i++) w8(m, bank | ((base + i) & 0xFFFF), mode == 1 ? 0x00 : 0xFF);
      }
      stp++;                                                          // 0234 INC A / STA $51
      if (stp >= 0x20) { w8(m, WRAM_AT(FV_WIPE_STEP), 0); w8(m, WRAM_AT(FV_WIPE_MODE), 0); }  // 0237 CMP #20 / BMI / 023B STZ $51 / STZ $50
      else w8(m, WRAM_AT(FV_WIPE_STEP), (uint8_t)stp);
    }
    w8(m, WRAM_AT(FR_HDMAEN_SHADOW), (uint8_t)(r8(m, WRAM_AT(FR_HDMAEN_SHADOW)) | 0x80));  // 22FE LDA #80 / TSB $28
    w8(m, WRAM_AT(FR_INIDISP_SHADOW), 0x0F); sc->bright = 0x0F;       // 2302 LDA #0F / STA $19
  } else if (r8(m, WRAM_AT(FV_WIPE_EDGE)) < 2) {                      // 2307 LDA $3C / CMP #02 / BCS
    w8(m, WRAM_AT(FV_TMW_SHADOW), 0); w8(m, WRAM_AT(FV_TSW_SHADOW), 0);
    w8(m, WRAM_AT(FR_W12SEL_SHADOW), 0); w8(m, WRAM_AT(FR_W34SEL_SHADOW), 0); w8(m, WRAM_AT(FR_WOBJSEL_SHADOW), 0);
    w8(m, WRAM_AT(FR_WH3_SHADOW), 0);
    w8(m, WRAM_AT(FR_HDMAEN_SHADOW), (uint8_t)(r8(m, WRAM_AT(FR_HDMAEN_SHADOW)) & ~0x80));
  }
}

// ---- Iris: C0/21E1's entries 1 and 2 (disasm/notes/field_iris_window.md) ----
// Op 0xFF 90 (C0/4036) stores centre and target radius ($013A/$013B/$013D) and sets $0139 = 1; op 0xFF 91 (C0/4055)
// sets 2. Each frame steps the radius $013C and rebuilds the window 1 table through C3/0077 (C0/220E / C0/2269).

// C3/0077 (`JSL C3/0008`, A = the argument; DP = $0300: $0350 / $0352 centre, $0354 radius, $0356/$0358 the table):
// a midpoint circle, ported per instruction with the carry (several ADC/SBC have no CLC/SEC). field_iris_window.md.
static uint16_t irisD16(Mem* m, int o) { return (uint16_t)r16(m, 0x7E0300u + (uint32_t)o); }
static void irisW16(Mem* m, int o, uint16_t v) { w16(m, 0x7E0300u + (uint32_t)o, v); }
static void irisMvn(Mem* m, uint32_t bank, uint16_t src, uint16_t dst, uint16_t cnt) {   // MVN: A+1 bytes, ascending
  for (uint32_t k = 0; k <= cnt; k++)
    w8(m, bank | (uint16_t)(dst + k), r8(m, bank | (uint16_t)(src + k)));
}
static void irisFill(Mem* m, uint32_t bank, uint16_t x, uint16_t n) {        // C3/01CA: X = start, $F0 = count - 1
  w16(m, bank | x, 0x0001);                                                  // 01CD LDA #0001 / STA $0000,X
  irisMvn(m, bank, x, (uint16_t)(x + 2), n);                                 // 01CA TXY / INY / INY ... MVN
}
void ctIrisCircle(Mem* m, uint8_t arg) {
  w8(m, WRAM_AT(WR_CIRCLE_X + 1), 0); w8(m, WRAM_AT(WR_CIRCLE_Y + 1), 0); w8(m, WRAM_AT(WR_CIRCLE_RADIUS + 1), 0);  // 0089-008D STZ $51 / $53 / $55
  uint32_t bank = (r8(m, WRAM_AT(WR_CIRCLE_LINES_PTR + 2)) & 1) ? 0x7F0000u : 0x7E0000u;  // 008F LDA $58 / LSR / BCS -> DB 7F, else 7E
  uint16_t base = irisD16(m, 0x56), cx = irisD16(m, 0x50), cy = irisD16(m, 0x52), r = irisD16(m, 0x54);
  if (r == 0) {                                                              // 009E LDA $54 / BNE
    irisW16(m, 0xF0, 0x01C0); irisFill(m, bank, base, 0x01C0);              // 00A2 PLA / LDA #01C0 / JSR C3/01C6
    return;
  }
  uint32_t A, C;
  uint16_t X = r, Y = 0;                                                     // 00AC TAX
  C = (r >> 15) & 1; A = (uint16_t)(r << 1);                                 // 00AD ASL A
  irisW16(m, 0xF2, (uint16_t)A);                                             // 00AE STA $F2
  { uint32_t t = 3u - A - (1u - C); C = (t & 0x10000) ? 0 : 1; A = t & 0xFFFF; }   // 00B0 LDA #0003 / SBC $F2
  irisW16(m, 0xF2, (uint16_t)A);
  A = (uint16_t)(cy << 1); C = (cy >> 15) & 1;                               // 00BA LDA $52 / ASL A
  { uint32_t t = A + base; C = t >> 16; A = t & 0xFFFF; }                   // 00BD CLC / ADC $56
  irisW16(m, 0xF4, (uint16_t)A);                                             // 00C0 STA $F4
  uint16_t pushedF4 = (uint16_t)A;                                           // 00C2 PHA
  C = A & 1; A >>= 1; irisW16(m, 0xF6, (uint16_t)A);                         // 00C3 LSR A / STA $F6
  for (;;) {
    irisW16(m, 0xF0, X);                                                     // 00C6 STX $F0
    { uint32_t t = (uint32_t)irisD16(m, 0xF6) - X - (1u - C); C = (t & 0x10000) ? 0 : 1; A = t & 0xFFFF; }   // LDA $F6 / SBC $F0
    C = (A >> 15) & 1; A = (A << 1) & 0xFFFF;                                // 00CC ASL A
    uint16_t xa = (uint16_t)A;                                               // 00CD TAX
    A = ((uint16_t)~Y + 1) & 0xFFFF;                                         // 00CE TYA / EOR #FFFF / INC A
    { uint32_t t = A + cx + C; C = t >> 16; A = t & 0xFFFF; }                // 00D3 ADC $50
    if (A & 0x8000) A = 0;                                                   // 00D5 BPL / LDA #0000
    w16(m, bank | xa, (int)A);                                               // 00DA STA $0000,X
    { uint32_t t = (uint32_t)Y + cx + C; C = t >> 16; A = t & 0xFFFF; }      // 00DD TYA / ADC $50
    C = A >= 0x00FF; if (!(((A - 0x00FF) & 0xFFFF) & 0x8000)) A = 0x00FF;    // 00E0 CMP #00FF / BMI / LDA #00FF
    w8(m, bank | (uint16_t)(xa + 1), (int)(A & 0xFF));                       // 00EA STA $0001,X (8-bit)
    X = irisD16(m, 0xF0);                                                    // 00EF LDX $F0
    irisW16(m, 0xF0, Y);                                                     // 00F1 STY $F0
    Y = (uint16_t)(irisD16(m, 0xF4) - 2); irisW16(m, 0xF4, Y);              // 00F3 LDY $F4 / DEY / DEY / STY $F4
    A = ((uint16_t)~X + 1) & 0xFFFF;                                         // 00F9 TXA / EOR #FFFF / INC A
    { uint32_t t = A + cx + C; C = t >> 16; A = t & 0xFFFF; }                // 00FE ADC $50
    if (A & 0x8000) A = 0;                                                   // 0100 BPL / LDA #0000
    w16(m, bank | Y, (int)A);                                                // 0105 STA $0000,Y
    { uint32_t t = (uint32_t)X + cx; C = t >> 16; A = t & 0xFFFF; }          // 0108 TXA / CLC / ADC $50
    C = A >= 0x00FF; if (!(((A - 0x00FF) & 0xFFFF) & 0x8000)) A = 0x00FF;    // 010C CMP #00FF / BMI / LDA #00FF
    w8(m, bank | (uint16_t)(Y + 1), (int)(A & 0xFF));                        // 0116 STA $0001,Y
    Y = irisD16(m, 0xF0);                                                    // 011B LDY $F0
    uint16_t f2 = irisD16(m, 0xF2);
    if (f2 & 0x8000) {                                                       // 011D LDA $F2 / BPL ->0129
      A = Y; C = (A >> 15) & 1; A = (A << 1) & 0xFFFF; C = (A >> 15) & 1; A = (A << 1) & 0xFFFF;   // TYA / ASL / ASL
      { uint32_t t = A + 6 + C; C = t >> 16; A = t & 0xFFFF; }               // 0124 ADC #0006
    } else {
      A = Y; irisW16(m, 0xF0, X); X = (uint16_t)(X - 1);                     // 0129 TYA / STX $F0 / DEX
      { uint32_t t = A - (uint32_t)irisD16(m, 0xF0) - (1u - C); C = (t & 0x10000) ? 0 : 1; A = t & 0xFFFF; }   // SBC $F0
      C = (A >> 15) & 1; A = (A << 1) & 0xFFFF; C = (A >> 15) & 1; A = (A << 1) & 0xFFFF;   // ASL / ASL
      { uint32_t t = A + 0x0A + C; C = t >> 16; A = t & 0xFFFF; }            // 0131 ADC #000A
    }
    { uint32_t t = A + f2 + C; C = t >> 16; A = t & 0xFFFF; }                // 0134 ADC $F2
    irisW16(m, 0xF2, (uint16_t)A);                                           // 0136 STA $F2
    irisW16(m, 0xF0, Y); Y = (uint16_t)(Y + 1);                              // 0138 STY $F0 / INY
    uint16_t d = (uint16_t)(X - irisD16(m, 0xF0)); C = X >= irisD16(m, 0xF0);   // 013B CPX $F0
    if (d & 0x8000) break;                                                   // 013D BPL ->00C6
  }
  Y = pushedF4; X = Y;                                                       // 013F PLY / TYX
  irisW16(m, 0xF0, (uint16_t)(r + 1));                                       // 0141 LDA $54 / INC A / STA $F0
  irisW16(m, 0xF2, arg);                                                     // 0146 PLA / STA $F2
  uint16_t a2;
  if ((arg & 0x7F) == 0) {                                                   // 0149 AND #007F / BEQ ->0177
    do {                                                                     // 0177 DEX / DEX / LDA $0000,X / STA $0000,Y
      X = (uint16_t)(X - 2); w16(m, bank | Y, r16(m, bank | X)); Y = (uint16_t)(Y + 2);
      irisW16(m, 0xF0, (uint16_t)(irisD16(m, 0xF0) - 1));
    } while (irisD16(m, 0xF0));
    if (arg & 0x80) return;                                                  // 0185 LDA $F2 / BIT #0080 / BNE
    a2 = r;                                                                  // 018C LDA $54
  } else if ((arg & 0x7F) == 1) {                                            // 014E CMP #0001 / BNE -> exit
    uint16_t f0 = (uint16_t)(irisD16(m, 0xF0) >> 1); irisW16(m, 0xF0, f0);   // 0153 LSR $F0
    if ((f0 & 0x8000) || f0 == 0) return;                                    // 0155 LDA $F0 / BMI / BEQ
    do {                                                                     // 015B DEX x4 / LDA / STA / INY x2
      X = (uint16_t)(X - 4); w16(m, bank | Y, r16(m, bank | X)); Y = (uint16_t)(Y + 2);
      irisW16(m, 0xF0, (uint16_t)(irisD16(m, 0xF0) - 1));
    } while (irisD16(m, 0xF0));
    if (arg & 0x80) return;                                                  // 016B LDA $F2 / BIT #0080 / BNE
    a2 = (uint16_t)(r >> 1);                                                 // 0172 LDA $54 / LSR A
  } else return;
  a2 = (uint16_t)(a2 + cy);                                                  // 018E CLC / ADC $52
  if (((uint16_t)(a2 - 0x00DF) & 0x8000)) {                                  // 0191 CMP #00DF / BPL ->01AB
    irisW16(m, 0xF0, a2);                                                    // 0196 STA $F0
    uint16_t xs = (uint16_t)((a2 << 1) + base);                              // 0198 ASL A / CLC / ADC $56 / TAX
    uint16_t n = (uint16_t)((uint16_t)(0x00E0 - a2 - 1) * 2 - 1);            // 019D LDA #00E0 / SEC / SBC $F0 / DEC / ASL / DEC
    irisW16(m, 0xF0, n); irisFill(m, bank, xs, n);                           // 01A6 STA $F0 / JSR C3/01CA
  }
  uint16_t top = (uint16_t)(cy - r);                                         // 01AB LDA $52 / SEC / SBC $54
  if (!(top & 0x8000) && top != 0 && top != 1) {                             // 01B0 CMP #0001 / BMI / BEQ -> exit
    uint16_t n = (uint16_t)((uint16_t)(top - 1) * 2 - 1);                    // 01B7 DEC / ASL / DEC
    irisW16(m, 0xF0, n); irisFill(m, bank, base, n);                         // 01BA JSR C3/01C6 (STA $F0 / LDX $56)
  }
}
// C3/0077 on a flat 128 KB image, for ct.exe --sweepiris.
void CtIrisCircleImage(uint8_t* w128, uint8_t arg) {
  if (w128) ctIrisCircle((Mem*)w128, arg);
}
// After a build into the buffer at `at`: what was asked for, and what it left there.
static int win1Built(const Mem* m, int at, int what) {
  const int k = at == kWin1Buf[1];
  gWin1Ask[k].what = (uint8_t)what;
  memcpy(gWin1Ask[k].left, (const uint8_t*)m + 0x10000 + kWin1Buf[k], WIN1_BYTES);
  return k;
}
// The buffer this picture shows, or -1 when it is not as a `what` left it.
static int win1Shown(const uint8_t* w128, int what) {
  const int k = w128[FR_HDMA_BUILD_FLAGS] & 1;                               // set A is shown while bit 0 is clear
  return gWin1Ask[k].what == what && !memcmp(gWin1Ask[k].left, w128 + 0x10000 + kWin1Buf[k], WIN1_BYTES) ? k : -1;
}
void ctCircleBuild(Mem* m, uint8_t arg) {
  ctIrisCircle(m, arg);
  if (gAheadSpec) return;
  const uint8_t* s = m->s;
  const int k = win1Built(m, s[WR_CIRCLE_LINES_PTR] | s[WR_CIRCLE_LINES_PTR + 1] << 8, WIN1_CIRCLE);
  gWin1Ask[k].cx = s[WR_CIRCLE_X]; gWin1Ask[k].cy = s[WR_CIRCLE_Y]; gWin1Ask[k].r = s[WR_CIRCLE_RADIUS]; gWin1Ask[k].arg = arg;
}
int CtVmCircleAsked(const uint8_t* w128, int* cx, int* cy, int* r, int* arg) {
  const int k = win1Shown(w128, WIN1_CIRCLE);
  if (k < 0) return 0;
  *cx = gWin1Ask[k].cx; *cy = gWin1Ask[k].cy; *r = gWin1Ask[k].r; *arg = gWin1Ask[k].arg;
  return 1;
}
// C0/2214-225F (the open) and C0/226F-22BA (the close): the window's shadows, the circle's parameters from $013A/$013B/
// $013C, `TSB $28` #20 (HDMA channel 5 on), the buffer by $0153, and `LDA #00 / JSL C3/0008`.
static void ctIrisBuild(Mem* m) {
  w8(m, WRAM_AT(FV_TMW_SHADOW), 0x17); w8(m, WRAM_AT(FV_TSW_SHADOW), 0x17);
  w8(m, WRAM_AT(FR_W12SEL_SHADOW), 0x22); w8(m, WRAM_AT(FR_W34SEL_SHADOW), 0x00);
  w8(m, WRAM_AT(FR_WOBJSEL_SHADOW), 0x00);
  w8(m, WRAM_AT(WR_CIRCLE_X), r8(m, WRAM_AT(FR_IRIS_CENTER_X)));
  w8(m, WRAM_AT(WR_CIRCLE_Y), r8(m, WRAM_AT(FR_IRIS_CENTER_Y)));
  w8(m, WRAM_AT(WR_CIRCLE_RADIUS), r8(m, WRAM_AT(FR_IRIS_RADIUS)));
  w8(m, WRAM_AT(FR_HDMAEN_SHADOW), r8(m, WRAM_AT(FR_HDMAEN_SHADOW)) | 0x20);
  uint16_t buf = r8(m, WRAM_AT(FR_HDMA_BUILD_FLAGS)) ? 0x17C8 : 0x1AC8;     // 223E LDA $53 / BEQ
  w16(m, WRAM_AT(WR_CIRCLE_LINES_PTR), buf); w8(m, WRAM_AT(WR_CIRCLE_LINES_PTR + 2), 0x7F);
  ctCircleBuild(m, 0x00);
}
static void ctIrisStep(Mem* m) {
  int st = r8(m, WRAM_AT(FR_WINDOW_FX_STATE));
  if (st == 1) {                                                             // C0/220E
    if (r8(m, WRAM_AT(FR_IRIS_RADIUS)) >= r8(m, WRAM_AT(FR_IRIS_TARGET_RADIUS))) {  // 220E LDA $3C / CMP $3D / BCS ->2263
      w8(m, WRAM_AT(FR_WINDOW_FX_STATE), 0); w8(m, WRAM_AT(FR_IRIS_RADIUS), r8(m, WRAM_AT(FR_IRIS_RADIUS)) - 1);  // 2263 STZ $39 / DEC $3C / BRA ->2214
    }
    ctIrisBuild(m);
    w8(m, WRAM_AT(FR_IRIS_RADIUS), r8(m, WRAM_AT(FR_IRIS_RADIUS)) + 1);     // 2260 INC $3C
  } else if (st == 2) {                                                      // C0/2269
    if (r8(m, WRAM_AT(FR_IRIS_RADIUS)) == 0) {                              // 2269 LDA $3C / BEQ ->22BC
      w8(m, WRAM_AT(FR_WINDOW_FX_STATE), 0); w8(m, WRAM_AT(FV_TMW_SHADOW), 0); w8(m, WRAM_AT(FV_TSW_SHADOW), 0);  // 22BC STZ $39 / ...
      w8(m, WRAM_AT(FR_W12SEL_SHADOW), 0); w8(m, WRAM_AT(FR_W34SEL_SHADOW), 0); w8(m, WRAM_AT(FR_WOBJSEL_SHADOW), 0);
      w8(m, WRAM_AT(FR_HDMAEN_SHADOW), r8(m, WRAM_AT(FR_HDMAEN_SHADOW)) & ~0x20);  // 22D3 LDA #20 / TRB $28
    } else {
      w8(m, WRAM_AT(FR_IRIS_RADIUS), r8(m, WRAM_AT(FR_IRIS_RADIUS)) - 1);   // 226D DEC $3C
      ctIrisBuild(m);
    }
  }
}
void ctIrisFrame(CtScene* sc) {
  ctIrisStep(sc->mem);
  sc->irisState = r8(sc->mem, WRAM_AT(FR_WINDOW_FX_STATE));                 // the C mirror the host reads
}

// ---- The circle as the colour window: C0/21E1's entries 4 and 5 (`FF 97` / `FF 98`) ----
// C0/232A (entry 4) is the iris's opening with the window as the colour window (WOBJSEL $0BDB = 20, CGWSEL $0BDE =
// 12) and C3/0077's argument 1 (an ellipse); C0/238A (entry 5) closes it into C0/23E2. field_iris_window.md.
static void ctColCircleBuild(Mem* m) {
  w8(m, WRAM_AT(FV_TMW_SHADOW), 0x17); w8(m, WRAM_AT(FV_TSW_SHADOW), 0x17);  // 2330-2336
  w8(m, WRAM_AT(FR_W12SEL_SHADOW), 0x00); w8(m, WRAM_AT(FR_W34SEL_SHADOW), 0x00);  // 233A-233F
  w8(m, WRAM_AT(FR_WOBJSEL_SHADOW), 0x20); w8(m, WRAM_AT(FR_CGWSEL_SHADOW), 0x12);  // 2342-2349
  w8(m, WRAM_AT(WR_CIRCLE_X), r8(m, WRAM_AT(FR_IRIS_CENTER_X)));  // 234C-2358
  w8(m, WRAM_AT(WR_CIRCLE_Y), r8(m, WRAM_AT(FR_IRIS_CENTER_Y)));
  w8(m, WRAM_AT(WR_CIRCLE_RADIUS), r8(m, WRAM_AT(FR_IRIS_RADIUS)));
  w8(m, WRAM_AT(FR_HDMAEN_SHADOW), r8(m, WRAM_AT(FR_HDMAEN_SHADOW)) | 0x20);  // 235B TSB $28
  uint16_t buf = r8(m, WRAM_AT(FR_HDMA_BUILD_FLAGS)) ? 0x17C8 : 0x1AC8;     // 235F LDA $53 / BEQ
  w16(m, WRAM_AT(WR_CIRCLE_LINES_PTR), buf); w8(m, WRAM_AT(WR_CIRCLE_LINES_PTR + 2), 0x7F);
  ctCircleBuild(m, 0x01);                                                    // 237B LDA #01 / JSL C3/0008
}
static void ctLineClose(Mem* m);   // C0/23E2 (below, with the quad)
void ctColCircleFrame(CtScene* sc) {
  Mem* m = sc->mem;
  int st = r8(m, WRAM_AT(FR_WINDOW_FX_STATE));
  if (st == 4) {                                                             // C0/232A
    if (r8(m, WRAM_AT(FR_IRIS_RADIUS)) >= r8(m, WRAM_AT(FR_IRIS_TARGET_RADIUS))) {  // 232A LDA $3C / CMP $3D / BCS ->2384
      w8(m, WRAM_AT(FR_WINDOW_FX_STATE), 0); w8(m, WRAM_AT(FR_IRIS_RADIUS), r8(m, WRAM_AT(FR_IRIS_RADIUS)) - 1);  // 2384 STZ $39 / DEC $3C / BRA ->2330
    }
    ctColCircleBuild(m);
    w8(m, WRAM_AT(FR_IRIS_RADIUS), r8(m, WRAM_AT(FR_IRIS_RADIUS)) + 1);     // 2381 INC $3C
  } else if (st == 5) {                                                      // C0/238A
    if (r8(m, WRAM_AT(FR_IRIS_RADIUS)) == 0) ctLineClose(m);                // 238A LDA $3C / BEQ ->23E2
    else { w8(m, WRAM_AT(FR_IRIS_RADIUS), r8(m, WRAM_AT(FR_IRIS_RADIUS)) - 1); ctColCircleBuild(m); }  // 238E DEC $3C, 2390..
  }
}

// ---- Fixed circles: C0/21E1's entries 7 / 8 (`FF 99`, C0/2514) and 9 / 0A (`FF 9A`, C0/2589) ----
// Two frames of set-up each, so the circle (C3/0077, argument 0) lands in both buffers of the $53 pair; the window
// stays until `FF 9C` -> C0/23E2. field_iris_window.md.
void ctFixedCircleFrame(CtScene* sc) {
  Mem* m = sc->mem;
  int st = r8(m, WRAM_AT(FR_WINDOW_FX_STATE)), nine = st >= 9;
  w8(m, WRAM_AT(FV_TMW_SHADOW), 0x17); w8(m, WRAM_AT(FV_TSW_SHADOW), 0x00);  // 2514-251C / 2589-2591
  if (!nine) {
    w8(m, WRAM_AT(FR_W12SEL_SHADOW), 0x00); w8(m, WRAM_AT(FR_WOBJSEL_SHADOW), 0x00);  // 2520-252A
    w8(m, WRAM_AT(FR_W34SEL_SHADOW), 0x03);
    w8(m, WRAM_AT(FR_CGWSEL_SHADOW), 0x22);                                 // 252D
    w8(m, WRAM_AT(WR_CIRCLE_X), 0x7C); w8(m, WRAM_AT(WR_CIRCLE_Y), 0x06); w8(m, WRAM_AT(WR_CIRCLE_RADIUS), 0x29);  // 2532-253E
    w8(m, WRAM_AT(FR_HDMAEN_SHADOW), r8(m, WRAM_AT(FR_HDMAEN_SHADOW)) | 0x20);  // 2541 TSB $28
    w16(m, WRAM_AT(BR_FIELD_SCROLL_COUNTERS + 2 * 3), 0x0100);  // 2545-2556 (16-bit)
    w16(m, WRAM_AT(BR_FIELD_SCROLL_COUNTERS + 2 * 4), 0xF01D);
    w16(m, WRAM_AT(BR_FIELD_SCROLL_COUNTERS + 2 * 5), 0x01C0);
  } else {
    w8(m, WRAM_AT(FR_W12SEL_SHADOW), 0x20); w8(m, WRAM_AT(FR_WOBJSEL_SHADOW), 0x00);  // 2595-25A1
    w8(m, WRAM_AT(FR_W34SEL_SHADOW), 0x02);
    w8(m, WRAM_AT(FR_CGWSEL_SHADOW), 0x22);                                 // 25A4
    w8(m, WRAM_AT(FR_MAP_CGADSUB), 0x04); w8(m, WRAM_AT(FR_CGADSUB_SHADOW), 0x04);  // 25A9-25AE
    w8(m, WRAM_AT(FR_TM_SHADOW), 0x04); w8(m, WRAM_AT(B7_IMAGE(B7_FIELD_HDMA_TM)), 0x04);  // 25B1-25B6
    w8(m, WRAM_AT(FR_TS_SHADOW), 0x13); w8(m, WRAM_AT(B7_IMAGE(B7_FIELD_HDMA_TM) + 1), 0x13);  // 25BA-25BF
    w16(m, WRAM_AT(BR_FIELD_SCROLL_COUNTERS + 2 * 3), 0x0100);              // 25C3-25C8 (16-bit)
    w8(m, WRAM_AT(WR_CIRCLE_X), 0x7C); w8(m, WRAM_AT(WR_CIRCLE_Y), 0x06); w8(m, WRAM_AT(WR_CIRCLE_RADIUS), 0x27);  // 25CD-25D9
    w8(m, WRAM_AT(FR_HDMAEN_SHADOW), r8(m, WRAM_AT(FR_HDMAEN_SHADOW)) | 0x20);  // 25DC TSB $28
  }
  uint16_t buf = r8(m, WRAM_AT(FR_HDMA_BUILD_FLAGS)) ? 0x17C8 : 0x1AC8;     // 255B / 25E0 LDA $53 / BEQ
  w16(m, WRAM_AT(WR_CIRCLE_LINES_PTR), buf); w8(m, WRAM_AT(WR_CIRCLE_LINES_PTR + 2), 0x7F);
  ctCircleBuild(m, 0x00);                                                    // 2577 / 25FC LDA #00 / JSL C3/0008
  if (st == 7 || st == 9) w8(m, WRAM_AT(FR_WINDOW_FX_STATE), (uint8_t)(st + 1));  // 257D / 2602 CMP #07|#09 / BNE / INC $39
  else w8(m, WRAM_AT(FR_WINDOW_FX_STATE), 0);                               // 2586 / 260B STZ $39
}

// ---- Quad window: C0/21E1's entries 6 and 0E (disasm/notes/field_quad_window.md) ----
// Op 0xFE (C0/3F26) seeds eight 8.8 channels at $7F:1CE9.. and sets $0139 = 6; `FF 9C` (C0/41C4) sets 0E. Entry 6
// (C0/2409): the channels' high bytes become four vertices at $0360-$0367 and C3/0EFA fills window 1's table.

// C3/0EFA (`JSL C3/0011`, DP $0300): rasterizes the quad ($60..$67) edge by edge through C3/1025 into the (left,
// right) pairs of the table [$50]. The loops keep the carry (C3/1076 / 109F); checked by ct.exe --sweeppoly.
// field_quad_window.md.
static uint16_t polyD16(Mem* m, int o) { return (uint16_t)r16(m, 0x7E0300u + (uint32_t)o); }
static void polyW16(Mem* m, int o, uint16_t v) { w16(m, 0x7E0300u + (uint32_t)o, v); }
static uint8_t polyD8(Mem* m, int o) { return (uint8_t)r8(m, 0x7E0300u + (uint32_t)o); }
static void polyW8(Mem* m, int o, uint8_t v) { w8(m, 0x7E0300u + (uint32_t)o, v); }
static uint32_t polyLong(Mem* m, uint16_t y) {                              // [$50],Y / DB=$52:$0000,Y
  return (((uint32_t)polyD8(m, 0x52) << 16) | polyD16(m, 0x50)) + y;
}
static void ctPolyEdge(Mem* m) {                                             // C3/1025
  polyW8(m, 0x54, 0); polyW8(m, 0x58, 0); polyW8(m, 0x56, 0); polyW8(m, 0x5A, 0); polyW8(m, 0xFB, 0);   // 1032-103A STZ
  uint8_t ya = polyD8(m, 0x55), yb = polyD8(m, 0x59);
  uint8_t a8 = (uint8_t)(yb - ya);                                           // 103C LDA $59 / SEC / SBC $55
  if (a8 == 0) {                                                             // 1041 BEQ ->1001: a flat edge
    uint16_t y = (uint16_t)((polyD16(m, 0x55) & 0x00FF) << 1);               // 1003 LDA $55 / AND #00FF / ASL / TAY
    uint8_t xa = polyD8(m, 0x53), xb = polyD8(m, 0x57), second;
    if ((uint8_t)(xa - xb) & 0x80) { w8(m, polyLong(m, y), xa); second = xb; }   // 100C CMP $57 / BMI ->101A: STA [$50],Y
    else { w8(m, polyLong(m, y), xb); second = xa; }                         // 1012 LDA $57 / STA [$50],Y / LDA $53
    w8(m, polyLong(m, (uint16_t)(y + 2)), second);                           // 101E INY / INY / STA [$50],Y
    return;                                                                  // 1022 JMP C3/10BA
  }
  if (yb < ya) {                                                             // 1043 BCS ->1059 not taken: swap the ends
    uint16_t t = polyD16(m, 0x57), u = polyD16(m, 0x53);                     // 1045 LDY $57 / LDX $53 / STY $53 / STX $57
    polyW16(m, 0x53, t); polyW16(m, 0x57, u);
    t = polyD16(m, 0x59); u = polyD16(m, 0x55);                              // 104D LDY $59 / LDX $55 / STY $55 / STX $59
    polyW16(m, 0x55, t); polyW16(m, 0x59, u);
    a8 = (uint8_t)((u & 0xFF) - polyD8(m, 0x55));                            // 1055 TXA / SEC / SBC $55
  }
  polyW8(m, 0xFA, a8); polyW8(m, 0xF2, a8);                                  // 1059 STA $FA / STA $F2
  uint16_t Y = (uint16_t)((polyD16(m, 0x55) << 1) + polyD16(m, 0x50));       // 105F LDA $55 / ASL / CLC / ADC $50 / TAY
  uint16_t X = polyD16(m, 0x53);                                             // 1066 LDX $53
  uint32_t A, C;
  { uint32_t t = (uint32_t)polyD16(m, 0x57) - polyD16(m, 0x53); C = (t & 0x10000) ? 0 : 1; A = t & 0xFFFF; }   // 1068 SEC / SBC
  uint16_t fa = polyD16(m, 0xFA);
  int left = (A & 0x8000) != 0;                                              // 106D BMI ->1093
  if (!left) {
    polyW16(m, 0xF8, (uint16_t)A);                                           // 106F STA $F8
    { uint32_t t = A - fa; C = (t & 0x10000) ? 0 : 1; A = t & 0xFFFF; }      // 1071 SEC / SBC $FA
  } else {
    A = ((A ^ 0xFFFF) + 1) & 0xFFFF;                                         // 1093 EOR #FFFF / INC A (C kept: the borrow)
    polyW16(m, 0xF8, (uint16_t)A);                                           // 1097 STA $F8
    { uint32_t t = (uint32_t)fa - A - (1u - C); C = (t & 0x10000) ? 0 : 1; A = t & 0xFFFF; }   // 1099 LDA $FA / SBC $F8
  }
  polyW16(m, 0xFC, (uint16_t)A);                                             // 1074 / 109D STA $FC
  for (;;) {
    A = polyD16(m, 0xFC);                                                    // 1076 / 109F LDA $FC
    if (!(A & 0x8000)) {                                                     // BMI
      do {
        X = (uint16_t)(left ? X - 1 : X + 1);                                // 107A INX / 10A3 DEX
        { uint32_t t = A - fa - (1u - C); C = (t & 0x10000) ? 0 : 1; A = t & 0xFFFF; }   // SBC $FA
      } while (!(A & 0x8000));                                               // BPL
    }
    { uint32_t t = A + polyD16(m, 0xF8) + C; C = t >> 16; A = t & 0xFFFF; }  // 107F / 10A8 ADC $F8
    polyW16(m, 0xFC, (uint16_t)A);                                           // STA $FC
    w8(m, ((uint32_t)polyD8(m, 0x52) << 16) + Y, X & 0xFF);                  // TXA / SEP #20 / STA $0000,Y (DB = $52)
    Y = (uint16_t)(Y + 2);                                                   // INY / INY
    uint8_t n = (uint8_t)(polyD8(m, 0xF2) - 1); polyW8(m, 0xF2, n);          // DEC $F2
    if (!n) break;                                                           // REP #20 / BNE
  }
}
static void ctPolyQuad(Mem* m) {                                             // C3/0EFA
  polyW8(m, 0x69, 0);                                                        // 0F03 STZ $69
  uint16_t Y = 0x0F35; polyW16(m, 0xF6, Y);                                  // 0F05 LDY #0F35 / STY $F6
  uint8_t A = polyD8(m, 0x61);                                               // 0F0A LDA $61
  if (A >= polyD8(m, 0x63)) { Y = 0x0F48; A = polyD8(m, 0x63); }            // 0F0C CMP $63 / BCC
  if (A >= polyD8(m, 0x65)) { Y = 0x0F5B; A = polyD8(m, 0x65); }            // 0F15 CMP $65 / BCC
  if (A >= polyD8(m, 0x67)) { Y = 0x0F6E; A = polyD8(m, 0x67); }            // 0F1E CMP $67 / BCC
  polyW8(m, 0x68, A);                                                        // 0F27 STA $68
  polyW16(m, 0xF4, 4); polyW16(m, 0xF0, Y);                                  // 0F2B LDA #0004 / STA $F4 / STY $F0
  int e = Y == 0x0F35 ? 0 : Y == 0x0F48 ? 1 : Y == 0x0F5B ? 2 : 3;           // 0F32 JMP ($03F0)
  for (;;) {
    int vs = 0x60 + 2 * e, vn = e == 3 ? 0x60 : vs + 2;                      // 0F35 / 0F48 / 0F5B / 0F6E (16-bit loads)
    polyW16(m, 0x53, polyD16(m, vs)); polyW16(m, 0x55, polyD16(m, vs + 1));
    polyW16(m, 0x57, polyD16(m, vn)); polyW16(m, 0x59, polyD16(m, vn + 1));
    polyW16(m, 0x55, polyD16(m, 0x55) & 0x00FF);                            // 0F83 LDA #FF00 / TRB $55 / TRB $59
    polyW16(m, 0x59, polyD16(m, 0x59) & 0x00FF);
    if ((uint16_t)(polyD16(m, 0x59) - polyD16(m, 0x55)) & 0x8000) {          // 0F8A LDA $59 / CMP $55 / BPL
      if (polyD16(m, 0xF6)) {                                                // 0F90 LDA $F6 / BEQ
        polyW16(m, 0x50, (uint16_t)(polyD16(m, 0x50) + 1));                  // 0F94 INC $50: the second byte
        polyW16(m, 0x6A, polyD16(m, 0x55)); polyW16(m, 0xF6, 0);             // 0F96 LDA $55 / STA $6A / STZ $F6
      }
    }
    ctPolyEdge(m);                                                           // 0F9C JSL C3/1025
    uint16_t n = (uint16_t)(polyD16(m, 0xF4) - 1); polyW16(m, 0xF4, n);      // 0FA0 DEC $F4
    if (!n) break;                                                           // BEQ ->0FA5
    e = (e + 1) & 3;                                                         // RTS -> the next edge (0F81 BRA ->0F35)
  }
  int hi = polyD8(m, 0x52) & 1;                                              // 0FA6 LDA $52 / LSR A / PHP
  polyW16(m, 0x50, (uint16_t)(polyD16(m, 0x50) - 1));                        // 0FAA DEC $50
  uint16_t f0 = (uint16_t)((((uint16_t)(0x0100 - polyD16(m, 0x6A) - 1)) << 1) - 1);   // 0FAC LDA #0100 / CLC / SBC $6A / ASL / DEC
  polyW16(m, 0xF0, f0);                                                      // 0FB4 STA $F0
  uint16_t X = (uint16_t)((polyD16(m, 0x6A) << 1) + polyD16(m, 0x50));       // 0FB6 LDA $6A / ASL / CLC / ADC $50 / TAY / TAX
  w16(m, polyLong(m, 0), 0x0001);                                            // 0FBE LDA #0001 / STA [$50]
  uint32_t bank = hi ? 0x7F0000u : 0x7E0000u;                                // 0FC3 PLP / BCC ->0FE3 (the $7E twin)
  w16(m, bank | X, 0x0001);                                                  // 0FC6 / 0FE3 STA $7x0000,X
  if (!f0) return;                                                           // 0FCC LDA $F0 / BEQ
  irisMvn(m, bank, X, (uint16_t)(X + 2), f0);                                // INY / INY / MVN
  uint16_t b = polyD16(m, 0x50);                                             // 0FD3 LDX $50 / TXY / INY / INY
  uint16_t top = polyD16(m, 0x68);                                           // 0FD8 LDA $68 / BEQ
  if (!top) return;
  irisMvn(m, bank, b, (uint16_t)(b + 2), (uint16_t)((top << 1) - 1));        // 0FDC ASL / DEC / MVN
}
// C3/0EFA on a flat 128 KB image, for ct.exe --sweeppoly.
void CtPolyQuadImage(uint8_t* w128) {
  if (w128) ctPolyQuad((Mem*)w128);
}
static void ctQuadBuild(Mem* m) {
  const int at = m->s[FV_QUAD_LINES_PTR] | m->s[FV_QUAD_LINES_PTR + 1] << 8;   // (a flat quad leaves it one lower: 0FAA DEC $50)
  ctPolyQuad(m);
  if (gAheadSpec) return;
  const int k = win1Built(m, at, WIN1_QUAD);
  memcpy(gWin1Ask[k].corner, m->s + FV_QUAD_CORNERS, 8);
  gWin1Ask[k].foot = (uint16_t)(m->s[FV_QUAD_FOOT] | m->s[FV_QUAD_FOOT + 1] << 8);
}
int CtVmQuadAsked(const uint8_t* w128, int* x, int* y, int* foot) {
  const int k = win1Shown(w128, WIN1_QUAD);
  if (k < 0) return 0;
  for (int i = 0; i < 4; i++) { x[i] = gWin1Ask[k].corner[2 * i]; y[i] = gWin1Ask[k].corner[2 * i + 1]; }
  *foot = gWin1Ask[k].foot;
  return 1;
}
// C0/2409: entry 6, one frame of the line.
static void ctLineStep(Mem* m) {
  int cnt = r8(m, WRAM_AT(FV_QUAD_COUNTDOWN));
  if (cnt) w8(m, WRAM_AT(FV_QUAD_COUNTDOWN), cnt - 1);                      // 2409 LDA $7F1CE8 / BEQ / DEC A / STA
  else {                                                                     // 2416 STZ $39, the X deltas zeroed
    w8(m, WRAM_AT(FR_WINDOW_FX_STATE), 0);
    w16(m, WRAM_AT(FV_QUAD_CHAN_DELTA + 2 * 0), 0); w16(m, WRAM_AT(FV_QUAD_CHAN_DELTA + 2 * 2), 0);
    w16(m, WRAM_AT(FV_QUAD_CHAN_DELTA + 2 * 4), 0); w16(m, WRAM_AT(FV_QUAD_CHAN_DELTA + 2 * 6), 0);
  }
  w8(m, WRAM_AT(FV_TMW_SHADOW), 0x17); w8(m, WRAM_AT(FV_TSW_SHADOW), 0x17);  // 242F TMW / TSW
  w8(m, WRAM_AT(FR_W12SEL_SHADOW), 0x00); w8(m, WRAM_AT(FR_W34SEL_SHADOW), 0x00);  // 2439 W12SEL / W34SEL / WOBJSEL
  w8(m, WRAM_AT(FR_WOBJSEL_SHADOW), 0x20);
  w8(m, WRAM_AT(FR_CGWSEL_SHADOW), 0x12);                                   // 2446 CGWSEL
  for (int k = 0; k < 8; k++)                                                // 244B-2480: channel k's high byte -> $0360+k
    w8(m, WRAM_AT(FV_QUAD_CORNERS) + (uint32_t)k, r8(m, WRAM_AT(FV_QUAD_CHAN_VALUE + 1) + 2u * (uint32_t)k));
  w8(m, WRAM_AT(FR_HDMAEN_SHADOW), r8(m, WRAM_AT(FR_HDMAEN_SHADOW)) | 0x20);  // 2483 TSB $28 (HDMA channel 5)
  w16(m, WRAM_AT(FV_QUAD_LINES_PTR), r8(m, WRAM_AT(FR_HDMA_BUILD_FLAGS)) ? 0x17C8 : 0x1AC8);  // 2487 LDA $53 / BEQ / STX $0350
  w8(m, WRAM_AT(FV_QUAD_LINES_PTR + 2), 0x7F);
  ctQuadBuild(m);                                                            // 24A3 JSL C3/0011
  for (int k = 0; k < 8; k++) {                                              // 24A7-250D: value += delta, 16-bit, CLC
    uint32_t v = WRAM_AT(FV_QUAD_CHAN_VALUE) + 2u * (uint32_t)k, d = WRAM_AT(FV_QUAD_CHAN_DELTA) + 2u * (uint32_t)k;
    w16(m, v, (r16(m, v) + r16(m, d)) & 0xFFFF);
  }
}
// C0/23E2: entry 0E (`FF 9C`), the line's teardown.
static void ctLineClose(Mem* m) {
  w8(m, WRAM_AT(FR_WINDOW_FX_STATE), 0);                                    // 23E2 STZ $39
  w8(m, WRAM_AT(FV_TMW_SHADOW), 0x00); w8(m, WRAM_AT(FV_TSW_SHADOW), 0x00);
  w8(m, WRAM_AT(FR_W12SEL_SHADOW), 0x00); w8(m, WRAM_AT(FR_W34SEL_SHADOW), 0x00);
  w8(m, WRAM_AT(FR_WOBJSEL_SHADOW), 0x00);
  w8(m, WRAM_AT(FR_CGWSEL_SHADOW), 0x02);                                   // 23F9 CGWSEL
  w8(m, WRAM_AT(FR_COLDATA_SHADOW), 0xE0); w8(m, WRAM_AT(FV_COLDATA_TARGET), 0xE0);  // 23FE STA $21 / STA $22
  w8(m, WRAM_AT(FR_HDMAEN_SHADOW), r8(m, WRAM_AT(FR_HDMAEN_SHADOW)) & ~0x20);  // 2404 TRB $28
}
void ctLineFrame(CtScene* sc) {
  int st = r8(sc->mem, WRAM_AT(FR_WINDOW_FX_STATE));
  if (st == 6) ctLineStep(sc->mem);
  else if (st == 0x0E) ctLineClose(sc->mem);
}

