// title_intro.c -- the title sequence's machine (disasm/notes/title_intro.md); its picture is drawn by title_pic.c.
// The sequence engine's main loop (`$7E:3023 JSR $3176`) is a bare RTS; the NMI runs two WRAM hook lists: eight
// vblank slots at $7E:0940 (dispatcher $39BE) and sixteen tasks at $7E:0920/$0950 (dispatcher $398A, double-buffered
// by the NMI's MVN). A byte-code script (C3/0B03) installs and removes the tasks; its sixteen registers are the PPU
// shadow cells (reg0 mode-7 scale, reg1 BG1HOFS, reg2 BG1VOFS, reg6 ripple amplitude). This file holds that machine;
// what it shows is the frame part CtTitleIntro.pic (frame.h CtFrameTitle).
// Note (title_intro.md sec. 3): frame N shows the state the vblank hooks latched at N, so CtTitleIntroTick latches first
// and runs the tasks after.
#include <string.h>
#include "title_intro.h"
#include "tables/title_intro.h"
#include "tables/seq_credits.h"

#define CT_TI_SEQ_ID 2                   // $7E:0384 -- sequence 2 ($7E:3003 dispatches on it)

// ---- the overlay routines the machine dispatches on, by their $7E address ------------------------
enum { T_SCRIPT = 0x3749, T_PEND = 0x5BCF, T_MULSAVE = 0x37FA, T_WAVE = 0x5FFE, T_COPY = 0x5D32,
       T_START = 0x5B99, T_CLOCK = 0x5D01, T_SPIRAL = 0x5C98, T_LETTERS = 0x5D71, T_HANDS = 0x5D20,
       T_DAMP = 0x5BBF, T_SQUARE = 0x5E1E, T_EXIT = 0x34AB, T_FADE = 0x34C2,
       // entry 1's three, and $34E3 is the plain fade every stage's teardown uses
       T_FADEIN = 0x347A, T_CREDPAGE = 0x6BE5, T_FADEOUT = 0x34E3,
       // $7E:3754 is $3749 with `LDA #$0B00 / TCD` instead of `#$0A00`: the other register page.
       // Entry 3 installs both as separate tasks (sequence_table.md 8.1). Note: disassembled with an
       // 8-bit accumulator they misread as `LDA #$00 / ASL A / TCD`; the bytes are `A9 00 0A 5B` / `A9 00 0B 5B`.
       T_SCRIPTB = 0x3754 };
enum { V_CGRAM = 0x388B, V_OAM = 0x380B, V_OAMCLR = 0x3843, V_M7 = 0x5C57, V_OFFS = 0x6212 };

static uint8_t ovlScript(uint16_t a) {
  a -= CT_TITLE_SCRIPT_BASE;
  return a < sizeof ctTitleScript ? ctTitleScript[a] : 0;
}
static uint8_t ovlPkg(uint16_t a) {
  a -= CT_TITLE_PKG_BASE;
  return a < sizeof ctTitlePkg ? ctTitlePkg[a] : 0;
}
static uint16_t scr16(uint16_t a) { return (uint16_t)(ovlScript(a) | (ovlScript(a + 1) << 8)); }

// $7E:3465 (sine) / $7E:3461 (cosine) over the ROM's 1024-byte table. The first half is negated, and the
// closing `CPX #$0200` leaves a carry the callers' next ADC reads; it is kept for that, though the title's
// angles never set it (title_intro.md 2.1).
static uint16_t ctSin(uint16_t a, int* carry, int* neg) {
  int idx = a & 0x3FF;
  uint16_t v = ctTitleSin[idx];
  *carry = idx >= 0x200;
  if (idx < 0x200) v = (uint16_t)(-(int)v);
  *neg = (v & 0x8000) != 0;
  return v;
}
static uint16_t ctCos(uint16_t a, int* carry, int* neg) { return ctSin((uint16_t)(a + 0x100), carry, neg); }

// ---- $7E:31BF / $7E:339F: the overlay's 16x16->32 multiply and 32/16 divide ----------------------
static uint16_t fw(const CtTitleIntro* t, int a) { return (uint16_t)(t->f[a] | (t->f[a + 1] << 8)); }
static void fws(CtTitleIntro* t, int a, uint16_t v) { t->f[a] = (uint8_t)v; t->f[a + 1] = (uint8_t)(v >> 8); }

// $31BF is four hardware 8x8s. It zeroes $F6 (so $F7 too) and then ROLs the word at $F7, which rotates bit 7
// of the stale $F8 into the middle ADC as a carry. $F8 is the quotient the divide left there, shifted left
// by every multiply since; the swing depends on it.
static void ctMul(CtTitleIntro* t) {
  uint16_t f0 = fw(t, 0), f2 = fw(t, 2);
  unsigned p0 = (f2 & 0xFF) * (f0 & 0xFF);
  unsigned p1 = (f2 & 0xFF) * (f0 >> 8);
  unsigned p2 = (f2 >> 8) * (f0 & 0xFF);
  unsigned p3 = (f2 >> 8) * (f0 >> 8);
  fws(t, 4, (uint16_t)p0);
  unsigned word = (unsigned)t->f[8] << 8;            // $F7 was just cleared by `STZ $F6`
  unsigned sum = p1 + p2;
  unsigned rol = ((word << 1) | (sum > 0xFFFF)) & 0xFFFF;
  int cout = (word >> 15) & 1;                       // bit 7 of the old $F8
  t->f[7] = (uint8_t)rol;
  t->f[8] = (uint8_t)(rol >> 8);
  unsigned a = (sum & 0xFFFF) + fw(t, 5) + (unsigned)cout;
  fws(t, 5, (uint16_t)a);
  unsigned b = p3 + fw(t, 6) + (a > 0xFFFF);
  fws(t, 6, (uint16_t)b);
}

static void ctDiv(CtTitleIntro* t) {
  unsigned num = (unsigned)fw(t, 0) | ((unsigned)fw(t, 2) << 16);
  unsigned den = (unsigned)fw(t, 4) | ((unsigned)fw(t, 6) << 16);
  fws(t, 8, den ? (uint16_t)(num / den) : 0);
}

// A multiply as the tasks stage it: $F0 = a, $F2 = b, $F6 cleared, then $31BF; result word = $F5.
static uint16_t ctMulTo(CtTitleIntro* t, uint16_t a, uint16_t b) {
  fws(t, 0, a); fws(t, 2, b); fws(t, 6, 0);
  ctMul(t);
  return fw(t, 5);
}

// ---- the figures the title's sprites are (not the ROM's: what it draws, by name) ------------------
// The package a figure is, by name (frame.h CtTitleFigId); the letters' are ctTitleSlidePkg's, in its order.
static uint16_t figPkg(int id) {
  switch (id) {
    case CT_TITLE_FIG_CLOCK_TOP:    return 0x603F;
    case CT_TITLE_FIG_CLOCK_BOTTOM: return 0x60BC;
    case CT_TITLE_FIG_HANDS:        return 0x61B4;
    case CT_TITLE_FIG_1995:         return 0x6186;
    case CT_TITLE_FIG_SQUARE:       return 0x61A7;
    case CT_TITLE_FIG_COPYRIGHT:    return 0x61D9;
    default:                        return ctTitleSlidePkg[id - CT_TITLE_FIG_H];
  }
}
static int figLarge(int id) { return id == CT_TITLE_FIG_COPYRIGHT; }   // $7E:5D32 alone calls C3/0D5E
const char* CtTitleFigName(int id) {
  static const char* const name[CT_TITLE_FIGS] = { "clock top", "clock bottom", "H", "R", "O", "N", "O (last)", "hands", "1995",
                                                   "SQUARE", "copyright" };
  return id >= 0 && id < CT_TITLE_FIGS ? name[id] : "?";
}
static void figAdd(CtFrameTitleFigs* f, int id, int first, int x, int y) {
  if (f->n >= (int)(sizeof f->e / sizeof f->e[0])) return;
  CtFrameTitleFig* e = &f->e[f->n++];
  e->id = (uint8_t)id; e->first = (uint8_t)first; e->count = (uint8_t)(ovlPkg(figPkg(id)) - 1);
  e->x = (int16_t)x; e->y = (int16_t)y;
}
int CtTitleFigsOam(const CtFrameTitleFigs* f, uint8_t oam[CT_FRAME_OAM_BYTES]) {
  int slot = 0;
  memset(oam, 0xE0, CT_FRAME_OAM_HIGH); memset(oam + CT_FRAME_OAM_HIGH, 0, CT_FRAME_OAM_BYTES - CT_FRAME_OAM_HIGH);
  for (int k = 0; k < f->n; k++) {
    const CtFrameTitleFig* e = &f->e[k];
    const int large = figLarge(e->id);
    uint16_t p = (uint16_t)(figPkg(e->id) + 1);
    slot = e->first;
    for (int i = 0; i < e->count && slot < 128; i++, slot++, p += 4) {
      uint8_t* o = oam + slot * 4;
      int x = (uint16_t)(ovlPkg(p + 2) + e->x), hi = 0;
      if (large) { if (x >= 0x100) x = 0x101; hi = 2 | (x >> 8); }   // a 16x16 piece past the edge goes off the screen
      o[0] = (uint8_t)x; o[1] = (uint8_t)(ovlPkg(p + 3) + e->y);     // (an 8x8 one wraps round)
      o[2] = ovlPkg(p); o[3] = ovlPkg(p + 1);
      oam[CT_FRAME_OAM_HIGH + (slot >> 2)] |= (uint8_t)(hi << ((slot & 3) * 2));
    }
  }
  return slot;
}

// ---- C3/0D0E (8x8) and C3/0D5E (16x16): draw one sprite package into the OAM shadow --------------
// A package is [count+1][tile, attr, dx, dy] x n. Both drawers append at the $11 cursor and shift
// the high-table byte at $13 two bits per sprite: 0D0E shifts zeros in from the top (so every
// sprite it emits is 8x8 with x < 256), 0D5E rotates in the x-high bit and then a set bit (so every
// sprite it emits is 16x16). After four sprites the byte is full and $13 advances.
static void ctDrawPkg(CtTitleIntro* t, int id) {
  const uint16_t addr = figPkg(id);
  const int large = figLarge(id);
  int n = ovlPkg(addr) - 1;
  uint16_t y = t->cell[CT_TI_C11], x = t->cell[CT_TI_C13];
  figAdd(&t->figs, id, (y & 0x1FF) >> 2, t->cell[CT_TI_C15], t->cell[CT_TI_C17]);
  uint16_t p = (uint16_t)(addr + 1);
  for (int i = 0; i < n; i++, p += 4) {
    t->oam[(y + 2) & 0x1FF] = ovlPkg(p);
    t->oam[(y + 3) & 0x1FF] = ovlPkg(p + 1);
    int hi = 0x200 + ((x - 0x900) & 0x1F);
    if (large) {
      unsigned sx = (unsigned)(ovlPkg(p + 2) + t->cell[CT_TI_C15]) & 0xFFFF;
      if (sx >= 0x100) sx = 0x9801;                  // off screen: x = 257 via the high bit
      t->oam[y & 0x1FF] = (uint8_t)sx;
      int cin = (sx >> 15) & 1;                      // `ASL A` -> carry = bit 15
      uint8_t b = t->oam[hi];
      b = (uint8_t)((b >> 1) | (cin << 7));          // ROR A with that carry  -> x-high
      b = (uint8_t)((b >> 1) | 0x80);                // SEC / ROR A            -> size = 16x16
      t->oam[hi] = b;
      t->oam[(y + 1) & 0x1FF] = (uint8_t)(ovlPkg(p + 3) + t->cell[CT_TI_C17]);
    } else {
      t->oam[y & 0x1FF] = (uint8_t)(ovlPkg(p + 2) + t->cell[CT_TI_C15]);
      t->oam[(y + 1) & 0x1FF] = (uint8_t)(ovlPkg(p + 3) + t->cell[CT_TI_C17]);
      if (t->oam[hi]) t->oam[hi] >>= 2;
    }
    y = (uint16_t)(y + 4);
    if ((y & 0x0F) == 0) x++;
  }
  t->cell[CT_TI_C11] = y;
  t->cell[CT_TI_C13] = x;
}

// ---- the task/hook lists ($7E:395E installs, $39A7 removes) --------------------------------------
static void listAdd(uint16_t* l, int n, uint16_t v) {
  for (int i = 0; i < n; i++) if (!l[i]) { l[i] = v; return; }
}
static void listDel(uint16_t* l, int n, uint16_t v) {
  for (int i = 0; i < n; i++) if (l[i] == v) { l[i] = 0; return; }
}
// $7E:39B1 -- "replace me with X": the same pops as the delete exit, then `STA $0920,X` with the
// dispatcher's own cursor, so the new task takes over the slot the old one was running in.
static void listSwap(uint16_t* l, int n, uint16_t from, uint16_t to) {
  for (int i = 0; i < n; i++) if (l[i] == from) { l[i] = to; return; }
}

// ---- the palette jobs: the ROM's twelve 12-byte records at $7E:0520, run by FD/E39C --------------
// +0 kind (high nibble) | +1 first CGRAM index | +2 count | +3 step | +4 tick | +5 period
// +6 blend mode | +7 level | +8 target. The level walks toward the target by `step` every `period`
// frames; the frame it would pass the target the record copies the base palette back and frees
// itself (FD/E624 / FD/E8AC), so the settled screen is the untouched palette, not the last blend.
static void ctPalRestore(CtTitleIntro* t, const uint8_t* r) {
  for (int i = 0; i < r[2]; i++) t->palShadow[(r[1] + i) & 0xFF] = ctTitlePal0[(r[1] + i) & 0xFF];
}

static void ctPalBlend(CtTitleIntro* t, const uint8_t* r, int kind) {
  int lvl = r[7];
  for (int i = 0; i < r[2]; i++) {
    uint16_t c = ctTitlePal0[(r[1] + i) & 0xFF];
    int rd = c & 31, gn = (c >> 5) & 31, bl = (c >> 10) & 31, r2, g2, b2;
    if (kind == 5) {                                 // FD/E64F -- scale every component by level/256
      r2 = (lvl * rd) >> 8; g2 = (lvl * gn) >> 8; b2 = (lvl * bl) >> 8;
    } else {                                         // FD/EA5C -- blend R and G toward 31; B := 0
      r2 = (rd + ((lvl * (31 - rd)) >> 8)) & 31;
      g2 = ((gn * 8 + ((lvl * (248 - gn * 8)) >> 8)) & 0xF8) >> 3;
      b2 = 0;
    }
    t->palShadow[(r[1] + i) & 0xFF] = (uint16_t)((b2 << 10) | (g2 << 5) | r2);
  }
}

static void ctJobsRun(CtTitleIntro* t) {
  for (int j = 0; j < 12; j++) {
    uint8_t* r = t->job[j];
    if (!r[0]) continue;
    r[4]++;
    if (r[4] != r[5]) continue;
    r[4] = 0;
    int lvl = r[7], step = r[3], tgt = r[8], n;
    if (lvl < tgt) {
      n = lvl + step;
      if (n > 0xFF) { ctPalRestore(t, r); r[0] = 0; continue; }
      if (n >= tgt) { r[0] = 0; n = tgt; }
    } else {
      n = lvl - step;
      if (n < 0) { ctPalRestore(t, r); r[0] = 0; continue; }
      if (n < tgt) { r[0] = 0; n = tgt; }            // BCS keeps the job alive at n == target
    }
    r[7] = (uint8_t)n;
    ctPalBlend(t, r, r[0] >> 4);
  }
}

// ---- the tasks -----------------------------------------------------------------------------------
// $7E:5BCF -- the mode-7 pendulum. angle += 7, amplitude -= 1 (floored at 1), theta = $200 +
// (cos(angle)*amplitude >> 18), and the matrix is cos/sin(theta) * the script's scale. BG1VOFS is
// 65536/scale - 256.
static void ctTaskPendulum(CtTitleIntro* t) {
  int c, neg;
  t->cell[CT_TI_C66] = (uint16_t)(t->cell[CT_TI_C66] + 7);
  uint16_t v = ctCos(t->cell[CT_TI_C66], &c, &neg);
  uint16_t a = ctMulTo(t, neg ? (uint16_t)-(int)v : v, t->cell[CT_TI_C6C]);
  a >>= 2;
  if (neg) a = (uint16_t)-(int)a;
  t->cell[CT_TI_CFE] = (uint16_t)(a + 0x200);        // an explicit CLC precedes this ADC

  uint16_t v2 = ctCos(t->cell[CT_TI_CFE], &c, &neg);
  uint16_t ma = (uint16_t)(ctMulTo(t, v2, t->scr[0].reg[0]) + 1);
  t->cell[CT_TI_C5A] = t->cell[CT_TI_C60] = ma;

  uint16_t v3 = ctSin(t->cell[CT_TI_CFE], &c, &neg);
  uint16_t mb = ctMulTo(t, neg ? (uint16_t)-(int)v3 : v3, t->scr[0].reg[0]);
  if (neg) mb = (uint16_t)-(int)mb;
  t->cell[CT_TI_C5C] = mb;
  t->cell[CT_TI_C5E] = (uint16_t)-(int)mb;

  fws(t, 0, 0); fws(t, 6, 0); fws(t, 2, 1); fws(t, 4, t->scr[0].reg[0]);
  ctDiv(t);
  t->scr[0].reg[2] = (uint16_t)(fw(t, 8) - 0x100);
  t->cell[CT_TI_C6C] = t->cell[CT_TI_C6C] - 1 ? (uint16_t)(t->cell[CT_TI_C6C] - 1) : 1;
}

// $7E:5FFE -- the offset-per-tile ripple. The 32 words at $0C40 are BG3's second tilemap row, which
// mode 2 reads as a per-column vertical offset for BG1; the table shifts one column per frame and a
// fresh sin(frame * 16) * reg6 enters at the left, so the wave travels across the TRIGGER logo and
// dies out as the damping task counts reg6 down to zero.
static void ctTaskWave(CtTitleIntro* t) {
  memmove(t->waveTail + 1, t->waveTail, sizeof t->waveTail - sizeof t->waveTail[0]);
  t->waveTail[0] = t->wave[0x3F];                    // (host mod: what falls off the right end -- see waveTail)
  for (int i = 0x3E; i >= 0x20; i--) t->wave[i + 1] = t->wave[i];
  int c, neg;
  uint16_t v = ctSin((uint16_t)(t->cell[CT_TI_C08] << 4), &c, &neg);
  uint16_t a = ctMulTo(t, neg ? (uint16_t)-(int)v : v, t->scr[0].reg[6]);
  if (neg) a = (uint16_t)-(int)a;
  a = (uint16_t)(a - 0x4A);                          // an explicit SEC precedes this SBC
  t->wave[0x20] = (uint16_t)((a & 0x3FF) | 0x2000);  // bit 13 = "this offset is BG1's"
}

// $7E:5C98 -- the clock's spiral. It walks an angle down from $F8 in steps of 2 and puts the clock
// at (cos*216 - 32, sin*195 - 64); when the angle passes $70 it hands the screen to mode 2's layer
// set, arms the second half of the script and parks the clock at (56, 58).
static void ctTaskSpiral(CtTitleIntro* t) {
  uint16_t a = (uint16_t)(t->cell[CT_TI_C68] - 2);
  if ((int16_t)a < 0x70) {
    t->pic.tm = 0x13; t->pic.ts = 0x00;                      // one 16-bit store to $212C
    t->scr[0].ip = 0x5B51;
    t->cell[CT_TI_C62] = 0x38;
    t->cell[CT_TI_C64] = 0x3A;
    listDel(t->task, 16, T_SPIRAL);
    return;
  }
  t->cell[CT_TI_C68] = a;
  int c, neg;
  uint16_t v = ctCos(a, &c, &neg);
  uint16_t x = ctMulTo(t, neg ? (uint16_t)-(int)v : v, 0xD8);
  if (neg) x = (uint16_t)-(int)x;
  t->cell[CT_TI_C62] = (uint16_t)(x + 0xFFE0 + c);   // the sine's own CPX carry; always 0 here
  v = ctSin(a, &c, &neg);
  uint16_t y = ctMulTo(t, neg ? (uint16_t)-(int)v : v, 0xC3);
  t->cell[CT_TI_C64] = (uint16_t)(y + 0xFFC0 + c);
}

static void ctTaskClock(CtTitleIntro* t) {           // $7E:5D01 -- the clock face, in two halves
  t->cell[CT_TI_C15] = t->cell[CT_TI_C62];
  t->cell[CT_TI_C17] = t->cell[CT_TI_C64];
  ctDrawPkg(t, CT_TITLE_FIG_CLOCK_TOP);
  t->cell[CT_TI_C17] = (uint16_t)(t->cell[CT_TI_C64] + 0x40);
  ctDrawPkg(t, CT_TITLE_FIG_CLOCK_BOTTOM);
}

static void ctTaskHands(CtTitleIntro* t) {           // $7E:5D20 -- the clock hands
  t->cell[CT_TI_C17] = 0x64;
  t->cell[CT_TI_C15] = 0x3A;
  ctDrawPkg(t, CT_TITLE_FIG_HANDS);
}

// $7E:5D32 -- the copyright block: fourteen 16x16 sprites, and the sequence's own opening timer.
// It counts $0072 (seeded 110 by the script) down, installs the START handler when the count
// reaches 60, and deletes itself at zero, so the block shows for the first 110 frames.
static void ctTaskCopyright(CtTitleIntro* t) {
  t->cell[CT_TI_C15] = 0x90;
  t->cell[CT_TI_C17] = 0xB0;
  t->anchorLo = (uint8_t)((t->cell[CT_TI_C11] & 0x1FF) >> 2);
  ctDrawPkg(t, CT_TITLE_FIG_COPYRIGHT);
  t->anchorHi = (uint8_t)(((t->cell[CT_TI_C11] - 1) & 0x1FF) >> 2) + 1;   // (host mod: the slots it drew)
  t->cell[CT_TI_C72]--;
  if (!t->cell[CT_TI_C72]) { listDel(t->task, 16, T_COPY); return; }
  if (t->cell[CT_TI_C72] == 0x3C) { listAdd(t->task, 16, T_START); t->resetLock = 0; }   // 5D4A; 5D58 STZ $0396
}

// $7E:5D71 -- the five CHRONO letters, each sliding right at its own speed until it reaches its own
// target ($0046 current / $0050 target, 1/16 px).
static void ctTaskLetters(CtTitleIntro* t) {
  t->cell[CT_TI_C17] = 0x52;
  for (int i = 0; i < 5; i++) {
    uint16_t v = (uint16_t)(t->slide[i] + ctTitleSlideSpd[i]);
    if (v >= t->tgt[i]) v = t->tgt[i];
    t->slide[i] = v;
    t->cell[CT_TI_C15] = (uint16_t)((v >> 4) & 0xFF);
    ctDrawPkg(t, CT_TITLE_FIG_H + i);
  }
}

static void ctTaskSquare(CtTitleIntro* t) {          // $7E:5E1E -- "(c) 1995 SQUARE"
  t->cell[CT_TI_C17] = 0xD0;
  t->cell[CT_TI_C15] = 0x78;
  ctDrawPkg(t, CT_TITLE_FIG_1995);
  t->cell[CT_TI_C15] = 0xB8;
  ctDrawPkg(t, CT_TITLE_FIG_SQUARE);
}

// $7E:5BBF -- the ripple's damping: every 32 frames reg6 loses one, and the task deletes itself
// when reg6 hits zero, leaving the logo still.
static void ctTaskDamp(CtTitleIntro* t) {
  if (t->cell[CT_TI_C08] & 0x1F) return;
  t->scr[0].reg[6]--;
  if (!t->scr[0].reg[6]) listDel(t->task, 16, T_DAMP);
}

// $7E:5B99 -- start. The task leaves on any button ($0002 != 0), latches $0070 so it fires once, installs
// the exit and reads the pad again (`BIT #$30`, L or R) to decide whether to leave $7F0060 set. Without the
// flag the reboot falls through scene 433's test into the attract demo instead of the game.
// $006E (the script's handover near the end) makes the task a no-op.
static void ctTaskStart(CtTitleIntro* t) {
  if (t->cell[CT_TI_C6E] || t->cell[CT_TI_C70]) return;
  if (!t->joy) return;
  t->cell[CT_TI_C70] = (uint16_t)((t->cell[CT_TI_C70] & 0xFF00) | ((t->cell[CT_TI_C70] + 1) & 0xFF));
  listAdd(t->task, 16, T_EXIT);
  if (!(t->joy & 0x30)) t->exitFlag = 1;
  listDel(t->task, 16, T_START);
}

// $7E:34AB -- the exit. It asks the sound driver to fade the music ($1E00 = $81, $1E01 = $0040) and
// then replaces itself in its own slot with $34C2, the brightness ramp.
static void ctSndMail(CtTitleIntro* t, int off, uint8_t v) {
  if (t->snd.mail) t->snd.mail(t->snd.ctx, off, v);
}
static void ctSndPost(CtTitleIntro* t) {
  if (t->snd.post) t->snd.post(t->snd.ctx, NULL, NULL);
}

static void ctTaskExit(CtTitleIntro* t) {
  // `LDX #$0040 / STX $1E01` is a 16-bit store: $1E01 = $40 and $1E02 = $00. $1E03 is not touched and
  // goes out to $2143 with whatever the last command left in it.
  ctSndMail(t, 1, 0x40);
  ctSndMail(t, 2, 0x00);
  ctSndMail(t, 0, 0x81);
  ctSndPost(t);
  listSwap(t->task, 16, T_EXIT, T_FADE);
}

// $7E:34C2 -- the fade-out itself, and the only thing that ends this sequence. Every $038E frames
// the brightness shadow $038D loses one; the NMI pushes it to $2100 (or $80 -- forced blank -- once
// it is 0), so the whole screen dims 15 -> 0 while every other task keeps drawing. At zero it asks
// the driver to stop the music ($F0), sets $7E:0000 and deletes itself: sixteen frames from the
// button to the reboot (boot_loader.md sec. 3.2).
static void ctTaskFade(CtTitleIntro* t) {
  if (--t->briCnt) return;
  t->briCnt = t->briPeriod;
  if (--t->bri) return;
  ctSndMail(t, 0, 0xF0);                             // $34D5: the command byte alone
  ctSndPost(t);
  t->done = 1;
  listDel(t->task, 16, T_FADE);
}

// ---- Sequence-table entry 1: the staff credits ($7E:6B04) ----------------------------------------
// disasm/notes/sequence_table.md sec. 6. Three tasks and a setup on the engine above; entry 1 installs no
// vblank hook and runs no script ($0940 and $0A20 stay empty), so the stage is the two fades, a 90-frame
// hold, and what the setup puts in VRAM and OAM.

// $7E:347A -- the brightness fade in. The same four instructions as the title's $34C2 with the walk
// reversed and no sound: it counts $038F down, reloads it from $038E, steps $038D and leaves
// through $39A7 (delete self) the frame the brightness reaches $0F.
static void ctTaskFadeIn(CtTitleIntro* t) {
  if (--t->briCnt) return;
  t->briCnt = t->briPeriod;
  if (++t->bri != 0x0F) return;
  listDel(t->task, 16, T_FADEIN);
}

// $7E:34E3 -- the plain fade out: the title's $34C2 without the sound commands, and the teardown every entry
// shares. `INC $00` is the done flag the main loop at $7E:3026 polls.
// The frame it ends on is black, not the level 1 just latched: the task runs inside the NMI, the main loop sees
// $00 on its return and jumps to C0:0000, whose C0/0B4E stores `$2100 = 80` before line 0 (sequence_table.md).
static void ctTaskFadeOut(CtTitleIntro* t) {
  if (--t->briCnt) return;
  t->briCnt = t->briPeriod;
  if (--t->bri) return;
  t->done = 1;
  t->pic.bri = 0x80;                                   // C0/0B4E `LDA #80 / STA $2100`, in this same vblank
  listDel(t->task, 16, T_FADEOUT);
}

// $7E:6BE5 -- the page's clock. `LDA $08 / CMP #$005A` is 16-bit (the dispatcher enters with `REP #20`) and the
// common init clears $0000..$00FF, so the hold is 90 frames from the setup. It leaves through $39B1, not $39A7:
// the fade takes over this task's slot. The two stores (OAM cursor $11, pointer $13 = $0900) are the task's own;
// nothing in this stage reads them.
static void ctTaskCreditsPage(CtTitleIntro* t) {
  t->cell[CT_TI_C11] = 0;
  t->cell[CT_TI_C13] = 0x0900;
  if (t->cell[CT_TI_C08] != 0x005A) return;
  listSwap(t->task, 16, T_CREDPAGE, T_FADEOUT);
}

static uint8_t ctCredByte(uint16_t a) {
  a = (uint16_t)(a - CT_CRED_TEXT_BASE);
  return a < sizeof ctCredText ? ctCredText[a] : 0xFF;
}

// $7E:6C4D -- the BG1 tilemap writer. It runs with DP = $2100, so its "$16/$17" are VMADDL/VMADDH,
// its "$18/$19" are VMDATAL/VMDATAH and its "$80" is WMDATA: the text is streamed out of WRAM
// through the port the setup pointed at the page. A record is a tilemap word address and then a
// NUL-terminated string; $FF ends the stream. The tile is `char - $40`, and space ($20) is remapped
// to $40 first so it lands on tile 0 (the font starts at '@').
static void ctCredBgText(CtTitleIntro* t, uint16_t a) {
  for (;;) {
    uint8_t lo = ctCredByte(a++);
    if (lo == 0xFF) return;
    int adr = lo | (ctCredByte(a++) << 8);
    for (;;) {
      uint8_t c = ctCredByte(a++);
      if (!c) break;
      if (c == 0x20) c = 0x40;
      t->pic.vram[adr++ & 0x7FFF] = (uint8_t)(c - 0x40);  // `STA $18 / STZ $19`: the high byte is 0
    }
  }
}

// $7E:6C71 -- the same stream drawn as sprites. Note: its "$0015/$0017" are absolute WRAM (the pen's x and
// y), not the page-$2100 registers. The tile is `char - $21`, the attribute 0, a space draws nothing, and
// the pen advances five pixels per character either way (an 8x8 font kerned by overlapping its cells).
// It writes through $2104, the PPU's own OAM, not the $7E:0700 shadow; with no vblank hook nothing DMAs the
// shadow, so this OAM is what every frame of the page renders.
static void ctCredOamText(CtTitleIntro* t, uint16_t a) {
  int slot = 0;                                      // $2102 was zeroed: OAMDATA fills from sprite 0
  for (;;) {
    uint8_t x = ctCredByte(a++);
    if (x == 0xFF) return;
    uint8_t y = ctCredByte(a++);
    for (;;) {
      uint8_t c = ctCredByte(a++);
      if (!c) break;
      if (c != 0x20 && slot < 128) {
        t->pic.oam[slot * 4 + 0] = x;
        t->pic.oam[slot * 4 + 1] = y;
        t->pic.oam[slot * 4 + 2] = (uint8_t)(c - 0x21);
        t->pic.oam[slot * 4 + 3] = 0;
        slot++;
      }
      x = (uint8_t)(x + 5);                          // `LDA $0015 / CLC / ADC #05` -- eight bits
    }
  }
}

static void ctSetupCredits(CtTitleIntro* t) {        // $7E:6B04
  // $6BF9: four greys into both halves of the palette shadow ($7E:2200 BG, $7E:2300 OBJ); $7E:388B DMAs all
  // 512 bytes to CGRAM once the setup returns. Only these eight entries are read (palette 0 everywhere).
  static const uint16_t grey[4] = { 0x0000, 0x77BD, 0x4631, 0x1CE7 };
  for (int i = 0; i < 4; i++) { t->palShadow[i] = grey[i]; t->palShadow[0x80 + i] = grey[i]; }
  // The fonts: $6BF9 DMAs a 512-byte packet (ROM index $AE through $7E:3691 -> C3/0557) to VRAM
  // word $0000, and $66B0 expands a 2bpp source at $7F:0300 into word $0100, padding each tile's
  // upper two planes with zeroes so the sprites can use the same glyphs at 4bpp. Both are the
  // boot's work, so they are captured (tools/gen/seq_credits.py), like the title's chr.
  memcpy(t->pic.vram, ctCredFont, sizeof ctCredFont);
  // $6B1F: a fixed-source DMA of $0800 bytes out of $D2:0000 (which is zero) -- the 32x32
  // BG1 tilemap, cleared. Then the same trick twice on OAM: 32 bytes of $00 over the high table,
  // and 512 of the $E0 at $7E:4565 over the low one, which parks every sprite off screen.
  memset(&t->pic.vram[0x0400], 0, 0x0400 * sizeof t->pic.vram[0]);
  memset(t->pic.oam, 0xE0, 0x200);
  memset(t->pic.oam + 0x200, 0x00, 0x20);
  // $6B8A: `LDA $0382 / INC A / CMP #6 / BNE / LDA #1`. The common init does not clear $0382, so the
  // counter survives the overlay's reboot and each of the attract's five visits shows the next page.
  int page = t->page + 1;
  if (page == 6) page = 1;
  t->page = (uint8_t)page;
  ctCredBgText(t, ctCredBgPtr[page - 1]);
  ctCredOamText(t, ctCredOamPtr[page - 1]);
  t->pic.tm = 0x11;                                      // $212C: BG1 + OBJ
  t->pic.bg1sc = 0x04;                                   // $2107: the map at word $0400, 32x32
  t->pic.obsel = 0x00;                                   // $2101: OBJ tiles at word $0000, 8x8/16x16
  // $6BD2: `LDX #0101 / STX $038E` -- period 1, counter 1, so both fades step every frame.
  t->briPeriod = 1;
  t->briCnt = 1;
  listAdd(t->task, 16, T_FADEIN);
  listAdd(t->task, 16, T_CREDPAGE);
}

// ---- the $C3 script interpreter (C3/0B03), DP = $0A00 --------------------------------------------
// Assignments (bit 7 clear): 0R/1R take a 16-bit immediate (set / add), 2R/3R take a register index
// byte. Commands (bit 7 set) dispatch on the low nibble through C3/0B74, except high nibbles $80
// and $90, which are the loop-counter opcode (run / yield) at C3/0C92.
static void ctScriptCall(CtTitleIntro* t, int pg, uint16_t a) {
  static const uint8_t hands[9] = { 0x40, 0xB0, 0x0B, 0x02, 0x00, 0x01, 0x03, 0x80, 0x00 };
  static const uint8_t fade[9]  = { 0x50, 0xC0, 0x10, 0x04, 0x00, 0x01, 0x00, 0x00, 0xFF };
  if (a == 0x5DA7) {                                 // $7E:5DA7: BG mode 2, and BG1VOFS = $FFB9
    t->pic.mode = 2;
    t->scr[pg].reg[2] = 0xFFB9;
  } else if (a == 0x5DE9) {                          // the clock hands' white flash (kind 4, mode 3)
    memcpy(t->job[0], hands, sizeof hands);
  } else if (a == 0x5DB4) {                          // "(c) 1995 SQUARE" fading up (kind 5, mode 0)
    memcpy(t->job[0], fade, sizeof fade);
  }
}

// `JSL $C3:0AFF` with DP = $0A00 ($7E:3749, task T_SCRIPT) or $0B00 ($7E:3754, T_SCRIPTB).
// One dispatcher, two register pages -- sequence_table.md 8.1.
static void ctScriptRun(CtTitleIntro* t, int pg) {
  for (int guard = 0; guard < 4096; guard++) {
    uint8_t op = ovlScript(t->scr[pg].ip++);
    if (!(op & 0x80)) {
      int r = op & 0x0F, hi = op & 0xF0;
      if (hi & 0x20) {
        uint16_t v = t->scr[pg].reg[(ovlScript(t->scr[pg].ip++) & 0x1E) >> 1];
        t->scr[pg].reg[r] = (hi == 0x20) ? v : (uint16_t)(t->scr[pg].reg[r] + v);
      } else {
        uint16_t v = scr16(t->scr[pg].ip);
        t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 2);
        t->scr[pg].reg[r] = (hi == 0x00) ? v : (uint16_t)(t->scr[pg].reg[r] + v);
      }
      continue;
    }
    int hi = op & 0xF0, n = op & 0x0F;
    if (hi == 0x80 || hi == 0x90) {
      uint16_t lim = scr16(t->scr[pg].ip), tgt = scr16(t->scr[pg].ip + 2);
      if (pg == 0 && !t->scr[pg].ctr[n] && lim) {    // (host mod: a slide on BG1's scroll -- see slideFrom)
        uint16_t a = tgt, end = (uint16_t)(t->scr[pg].ip - 1); int add = 0, ok = 1;
        while (a < end && ok) {
          uint8_t b = ovlScript(a);
          if (b & 0x80) ok = 0;
          else if (b & 0x20) a = (uint16_t)(a + 2);
          else { if ((b & 0xF0) == 0x10 && (b & 0x0F) == 1) add += (int16_t)scr16((uint16_t)(a + 1)); else if ((b & 0x0F) == 1) ok = 0;
                 a = (uint16_t)(a + 3); }
        }
        if (ok && add) {
          t->pic.slideFrom = (int16_t)(t->scr[pg].reg[1] - add);
          t->pic.slideEnd = (int16_t)(t->scr[pg].reg[1] + add * lim); t->pic.slideOn = 1;
        }
      }
      if (t->scr[pg].ctr[n] && t->scr[pg].ctr[n] >= lim) {
        t->scr[pg].ctr[n] = 0;
        t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 4);
      } else {
        t->scr[pg].ctr[n]++;
        t->scr[pg].ip = tgt;
      }
      if (hi == 0x90) return;                        // $9n yields every iteration: a frame wait
      continue;
    }
    switch (n) {
      case 0x0: ctScriptCall(t, pg, scr16(t->scr[pg].ip)); t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 2); break;
      case 0x1: {                                       // byte poke into bank 0
        uint16_t a = scr16(t->scr[pg].ip);
        uint8_t v = ovlScript((uint16_t)(t->scr[pg].ip + 2));
        // `F1 006E 01` is the sequence's handover: $006E != 0 makes the start handler a no-op and the
        // next opcode installs $34AB, so the fade runs regardless of input. $34C2 ends the sequence,
        // fifteen frames of brightness later.
        if (a == 0x006E) t->cell[CT_TI_C6E] = v;
        t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 3);
        break;
      }
      case 0x2: {                                       // word poke into bank 0
        uint16_t a = scr16(t->scr[pg].ip), v = scr16((uint16_t)(t->scr[pg].ip + 2));
        if (a == 0x0072) t->cell[CT_TI_C72] = v;
        t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 4);
        break;
      }
      case 0x3: t->scr[pg].ret = (uint16_t)(t->scr[pg].ip + 2); t->scr[pg].ip = scr16(t->scr[pg].ip); break;
      case 0x4: t->scr[pg].ip = t->scr[pg].ret; break;
      case 0x5: t->scr[pg].ip++; break;                         // wait on the APU's $2142 handshake
      case 0x6: t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 4); break;   // sound command
      case 0x7: listDel(t->vbl, 8, scr16(t->scr[pg].ip));  t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 2); break;
      case 0x8: listAdd(t->vbl, 8, scr16(t->scr[pg].ip));  t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 2); break;
      case 0x9: listDel(t->task, 16, scr16(t->scr[pg].ip)); t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 2); break;
      case 0xA: listAdd(t->task, 16, scr16(t->scr[pg].ip)); t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 2); break;
      case 0xB: t->scr[pg].ip = (uint16_t)(t->scr[pg].ip + 2); break;   // a direct $21xx write
      case 0xC: return;                                 // yield
      case 0xD: t->scr[pg].ip = scr16(t->scr[pg].ip); return;           // jump + yield
      case 0xE: t->scr[pg].ip = scr16(t->scr[pg].ip); break;            // jump
      default:  t->scr[pg].ip--; t->done = 1; return;           // end: $7E:0000 = 1
    }
  }
}


// ---- one NMI -------------------------------------------------------------------------------------
void CtTitleIntroReset(CtTitleIntro* t) {
  if (!t) return;
  uint8_t page = t->page;                            // $0382 outlives every stage, this one included
  CtSoundPort snd = t->snd;                          // ...and the host's mailbox attachment is not machine state:
  memset(t, 0, sizeof *t);                           //    the title is re-opened by every `FF 02`, not only at boot
  t->page = page;
  t->snd = snd;
  t->frame = 0;
  t->resetLock = 1;                                  // 5B11 `F1 0396 01`, before the first NMI
  memcpy(t->scr[0].reg, ctTitleSeedReg, sizeof t->scr[0].reg);
  memcpy(t->scr[0].ctr, ctTitleSeedCtr, sizeof t->scr[0].ctr);
  t->scr[0].ip = CT_TITLE_SEED_IP;
  t->scr[0].ret = CT_TITLE_SEED_RET;
  memcpy(t->task, ctTitleSeedTask, sizeof t->task);
  memcpy(t->vbl, ctTitleSeedVbl, sizeof t->vbl);
  memcpy(t->cell, ctTitleSeedCell, sizeof t->cell);
  memcpy(t->slide, ctTitleSeedSlide, sizeof t->slide);
  memcpy(t->tgt, ctTitleSeedTgt, sizeof t->tgt);
  memcpy(t->wave, ctTitleSeedWave, sizeof t->wave);
  memcpy(t->oam, ctTitleSeedOam, sizeof t->oam);
  memcpy(t->f, ctTitleSeedScratch, sizeof t->f);
  memcpy(t->palShadow, ctTitleSeedPalShadow, sizeof t->palShadow);
  t->pic.mode = 7; t->pic.tm = 0x01; t->pic.ts = 0x10;
  // The title's layer registers as the oracle's `--ppuregs` reads them (map 6400/6000, chr 5000 both,
  // OBJ tiles 4000/5000).
  t->pic.bg1sc = 0x65; t->pic.bg2sc = 0x60; t->pic.bg12nba = 0x55; t->pic.obsel = 0x02; t->pic.mathOn = 0x21;
  // CGWSEL = $02: no clipping, no prevent-math, and bit 1 = add the subscreen rather than the fixed colour.
  t->pic.addSub = 1;
  t->stage = 2;
  memcpy(&t->pic.vram[CT_TITLE_VRAM_BASE], ctTitleVram, sizeof ctTitleVram);
  t->sndBusy = CT_TITLE_SEED_SNDBUSY;
  t->sndCur = CT_TITLE_SEED_SNDCUR;
  t->sndReq = CT_TITLE_SEED_SNDREQ;
  t->bri = CT_TITLE_SEED_BRI;
  t->briPeriod = CT_TITLE_SEED_BRIPER;
  t->briCnt = CT_TITLE_SEED_BRICNT;
  // (host mod) The seed's OAM is the buffer as the copyright task left it (its block in the slots up to the OAM pointer,
  // cell C11), so the anchor slots are seeded with it and the first latch (frame 0) carries the block's anchoring.
  for (int i = 0; i < 16; i++)
    if (t->task[i] == T_COPY && t->cell[CT_TI_C11]) {
      figAdd(&t->figs, CT_TITLE_FIG_COPYRIGHT, 0, 0x90, 0xB0);   // (5D32's place)
      t->anchorLo = 0;
      t->anchorHi = (uint8_t)(((t->cell[CT_TI_C11] - 1) & 0x1FF) >> 2) + 1;
      break;
    }
  t->frame = -1;                                     // the first tick produces frame 0
}

// $7E:3000: `JSR $3063` (the common init), then `LDA $0384 / AND #$1F / ASL A / TAX / JSR ($3043,X)`.
// The table is sixteen words but the mask allows 32 indices, so 16..31 read the init's own code as pointers
// (disasm/notes/sequence_table.md sec. 1).
// The common init ($3063) clears $0000..$00FF and $0900..$1DFF with a fixed-source DMA out of MPYL (0 here),
// zeroes the brightness and sound shadows, and resets the PPU from $7E:3102 (DP = $2100: BGMODE 0, BG12NBA 0,
// OBSEL $02, scrolls and colour math 0). $0382 is not cleared, so the credits' page counter survives.
// Only entry 1 (the credits) runs in this machine; the title is its own (CtTitleIntro). The other entries the game
// reaches have native stages of their own, opened from the field's sequence call (field.c; seq_*.c), listed under G1a
// item (1) in docs/ROADMAP.md.
typedef void (*CtSeqSetup)(CtTitleIntro*);
static CtSeqSetup ctSeqEntry(int entry) {
  switch (entry) {
    case 1:  return ctSetupCredits;                  // $7E:6B04 -- the staff credits
    default: return 0;                               // not this machine's (see above)
  }
}
// ...and each setup's price in master cycles, run with the NMI still off (C3/0014 `LDA #01 / STA $4200`).
long CtTitleIntroStageSetupCycles(int stage) {
  switch (stage & 0x1F) {
    // $7E:6B04: `CT_CALLROM_NONMI=1 ct.exe --callrom 7E6B04 --from <the attract at f2337, overlay decompressed>
    // --rega 0061` -> 10620 ops, 276020 cycles of which 8080 are DRAM refresh.
    case 1:  return 267940;
    default: return 0;
  }
}

int CtTitleIntroResetStage(CtTitleIntro* t, int stage) {
  if (!t) return 0;
  CtSeqSetup setup = ctSeqEntry(stage & 0x1F);
  if (!setup) return 0;                              // nothing is touched -- whatever was running
                                                     // in this machine keeps its state
  uint8_t page = t->page;                            // the one cell the init leaves alone
  CtSoundPort snd = t->snd;                          // ...and the host's mailbox attachment, which is not machine state
  memset(t, 0, sizeof *t);                           //   (CtTitleIntroReset keeps it too: a later title must still
  t->page = page;                                    //   post its song and its exit fade)
  t->snd = snd;
  t->stage = (uint8_t)(stage & 0x1F);
  t->briPeriod = 4; t->briCnt = 4;                   // $3063: `LDA #04 / STA $038E / STA $038F`
  t->pic.obsel = 0x02;                                   // $3102's PPU reset -- everything else is 0
  t->frame = -1;
  setup(t);
  // $7E:300D `JSR $388B` -- the same CGRAM DMA the title installs as a vblank hook, here run once
  // from the main dispatch, right after the setup and before the first NMI.
  memcpy(t->pic.cgram, t->palShadow, sizeof t->pic.cgram);
  return 1;
}

void CtTitleIntroInput(CtTitleIntro* t, uint16_t joy) { if (t) t->joy = joy; }
void CtTitleIntroSetSoundSink(CtTitleIntro* t, const CtSoundPort* s) {
  if (!t) return;
  if (s) t->snd = *s; else memset(&t->snd, 0, sizeof t->snd);
}

// The title's song, started by the setup: `$7E:5AA5 LDA #$30 / JSR $375F`. $375F is "play song A": the id into
// $1E01, the load command into $1E00, `LDX #$FFFF / STX $1E02`, then `JSL $C7:0004`. C7/0A39 then overwrites
// $1E02/$1E03 with the song's record ($C7:241D + id*2 -> $06/$C0 for song $30), so the mailbox reads `30 C0 06`
// for the rest of the sequence and the exit's $81 carries that $06 out to $2143. $375F also latches the id into
// $0389/$038A; the setup's spin on `$2143 & $0F` is the sink's `wait`.
void CtTitleIntroSetupSound(CtTitleIntro* t) {
  if (!t) return;
  t->sndReq = 0x30;                                  // $3761 STA $038A -- the song wanted
  t->sndCur = 0x30;                                  // $3764 STA $0389 -- ...and the song playing
  ctSndMail(t, 1, 0x30);                             // $3767 STA $1E01 -- the song id
  ctSndMail(t, 0, 0x10);                             // $376A LDA #$10 / STA $1E00
  ctSndMail(t, 2, 0xFF);                             // $376F LDX #$FFFF / STX $1E02 (two bytes)
  ctSndMail(t, 3, 0xFF);
  ctSndPost(t);                                      // $3775 JSL $C7:0004
  // $5AAA `LDA $2143 / AND #$0F / BEQ ->5AAA` -- the setup waits for the driver to answer before it
  // returns (over six frames on the oracle; title_intro.md sec. 12).
  if (t->snd.wait) t->snd.wait(t->snd.ctx);
}

// $7E:3177 -- the overlay's driver reset, run by the common init at the opening (30E9) and by the teardown before the
// reboot (302A). Five commands, each through $377E: `85 00`, `89`, `F2 00`, `F2 01`, `81 00 FF` (src/xlat/seq_c3.c
// L_7E3177). `$0384` bit 5 skips it (317A), so the credits ($61), the race ($60) and entry 3 ($63) never reach it.
// $377E is not C7/0004: it copies $1E03..$1E00 to $2143..$2140, spins on the echo and never clears the mailbox (so the
// fourth command rewrites only $1E01). The port's post is C7/0004's, which zeroes $1E00, so the bytes are kept here and
// written before every send; $1E03 is left alone. The last `81 00 FF` is not restored after the send: the ROM's next
// writer overwrites it in the same frame. disasm/notes/title_intro.md sec. 12.
static void ctSnd377E(CtTitleIntro* t, const uint8_t m[3]) {
  for (int k = 0; k < 3; k++) ctSndMail(t, k, m[k]);
  ctSndPost(t);
}
void CtTitleIntroDriverReset(CtTitleIntro* t, uint8_t seq) {
  if (!t || (seq & 0x20)) return;                    // 317A BIT #20 / BNE ->3176 (RTS)
  uint8_t m[3] = { 0, 0, 0 };
  m[2] = 0x00;                                       // 317E STZ $1E02
  m[0] = 0x85; m[1] = 0x00; ctSnd377E(t, m);         // 3181 LDX #0085 / STX $1E00 / 3187 JSR $377E
  m[0] = 0x89; ctSnd377E(t, m);                      // 318A LDA #89 / STA $1E00 / JSR $377E
  m[0] = 0xF2; ctSnd377E(t, m);                      // 3192 LDA #F2 / STA $1E00 / JSR $377E
  m[1] = 0x01; ctSnd377E(t, m);                      // 319A LDA #01 / STA $1E01 / JSR $377E
  m[1] = 0x00; m[2] = 0xFF;                          // 31A2 LDX #FF00 / STX $1E01
  m[0] = 0x81; ctSnd377E(t, m);                      // 31A8 LDA #81 / STA $1E00 / JMP $377E
}

// C3/09A4 -- the NMI's other half. C3/08B3 calls C3/08D0 (the frame, sec. 1) and then this song-change watcher:
// when the song wanted ($038A) differs from the song playing ($0389) it loads the wanted one. A caller that writes
// only $038A is making a request serviced on the next NMI; $375F writes both, so the title's song loads once.
static void ctNmiSound(CtTitleIntro* t) {
  if (t->sndBusy) return;                            // $09A6 LDA $0388 / BNE
  // $09AB LDA $0384 / BIT #$20 / BNE -- the sequence id gates the watcher off for entries $20-$3F
  // (never taken for entry 2).
  if (CT_TI_SEQ_ID & 0x20) return;
  if (t->sndReq == t->sndCur) return;                // $09B2 LDA $038A / $09B5 CMP $0389 / BEQ
  t->sndCur = t->sndReq;                             // $09BA STA $0389
  t->sndBusy = 1;                                    // $09BD INC $0388
  ctSndMail(t, 0, 0x10);                             // $09C0 LDA #$10 / STA $1E00
  ctSndMail(t, 1, t->sndReq);                        // $09C5 LDA $038A / STA $1E01
  ctSndMail(t, 2, 0xFF);                             // $09CB LDX #$FFFF / STX $1E02
  ctSndMail(t, 3, 0xFF);
  ctSndPost(t);                                      // $09D1 JSL $C7:0004
  t->sndBusy = 0;                                    // $09D5 STZ $0388
}

// The last frame before the script's own handover (`F1 006E 01`), i.e. the last frame at full
// brightness. The sequence itself runs on past this: fifteen more frames of $34C2's fade.
int CtTitleIntroFrames(void) { return 1990; }

int CtTitleIntroTick(CtTitleIntro* t) {
  if (!t) return 0;
  // ---- the vblank hook list ($7E:39BE over $0940) ----------------------------------------------
  // Everything these push is what the frame about to be drawn uses, so the latch is taken here and
  // the tasks below already belong to the next frame.
  for (int i = 0; i < 8; i++) {
    switch (t->vbl[i]) {
      case V_CGRAM:                                  // $388B: DMA $7E:2200 -> CGRAM
        memcpy(t->pic.cgram, t->palShadow, sizeof t->pic.cgram);
        break;
      case V_OAM: {                                  // $380B: $3870 finishes the last high byte,
        int hi = 0x200 + ((t->cell[CT_TI_C13] - 0x900) & 0x1F);   // then DMA $0700 -> OAM
        uint8_t b = t->oam[hi];
        for (int k = (t->cell[CT_TI_C11] >> 2) & 3; k != 4; k++)
          b = (uint8_t)((b >> 2) | 0x40);            // unused slots: x-high 1 -> off screen
        t->oam[hi] = b;
        memcpy(t->pic.oam, t->oam, sizeof t->pic.oam);
        t->pic.figs = t->figs; t->figs.n = 0;
        t->pic.anchorLo = t->anchorLo; t->pic.anchorHi = t->anchorHi; t->anchorLo = t->anchorHi = 0;
        t->cell[CT_TI_C11] = 0;
        t->cell[CT_TI_C13] = 0x900;
        break;
      }
      case V_OAMCLR:                                 // $3843: MPYL's $E0 over the 512 sprite bytes
        memset(t->oam, 0xE0, 0x200);
        break;
      case V_M7:                                     // $5C57: the matrix + BG1's scroll
        t->pic.at.m7[0] = (int16_t)t->cell[CT_TI_C5A];
        t->pic.at.m7[1] = (int16_t)t->cell[CT_TI_C5C];
        t->pic.at.m7[2] = (int16_t)t->cell[CT_TI_C5E];
        t->pic.at.m7[3] = (int16_t)t->cell[CT_TI_C60];
        t->pic.at.bg1h = t->scr[0].reg[1];
        t->pic.at.bg1v = t->scr[0].reg[2];
        break;
      case V_OFFS:                                   // $6212: the offset table -> VRAM, BG3HOFS
        memcpy(t->pic.offs, t->wave, sizeof t->pic.offs);
        memcpy(t->pic.offsTail, t->waveTail, sizeof t->pic.offsTail);
        t->pic.bg3h = t->cell[CT_TI_C44];
        break;
      default: break;
    }
  }
  // C3/08D0 at 30903, between the hook list and the tasks: `LDA $038D / BNE / LDA #80 / STA $2100`.
  // So the brightness belongs to the same latch as the shadows -- what is on screen this frame is
  // the value the tasks left last frame.
  t->pic.bri = t->bri ? t->bri : 0x80;
  t->cell[CT_TI_C08]++;                              // the NMI's own frame counter ($7E:0008)
  uint16_t live[16];
  memcpy(live, t->task, sizeof live);                // the NMI's MVN: tasks run off a snapshot
  for (int i = 0; i < 16; i++) {
    switch (live[i]) {
      case 0:          break;
      case T_SCRIPT:   ctScriptRun(t, 0); break;   // $7E:3749 -- DP = $0A00
      case T_SCRIPTB:  ctScriptRun(t, 1); break;   // $7E:3754 -- DP = $0B00, the same interpreter
      case T_PEND:     ctTaskPendulum(t); break;
      case T_WAVE:     ctTaskWave(t); break;
      case T_COPY:     ctTaskCopyright(t); break;
      case T_CLOCK:    ctTaskClock(t); break;
      case T_SPIRAL:   ctTaskSpiral(t); break;
      case T_LETTERS:  ctTaskLetters(t); break;
      case T_HANDS:    ctTaskHands(t); break;
      case T_SQUARE:   ctTaskSquare(t); break;
      case T_DAMP:     ctTaskDamp(t); break;
      case T_MULSAVE:  break;                        // $37FA only parks $4202 around a ROM call
      case T_START:    ctTaskStart(t); break;
      case T_EXIT:     ctTaskExit(t); break;
      case T_FADE:     ctTaskFade(t); break;
      case T_FADEIN:   ctTaskFadeIn(t); break;
      case T_CREDPAGE: ctTaskCreditsPage(t); break;
      case T_FADEOUT:  ctTaskFadeOut(t); break;
      default:         break;
    }
  }
  ctJobsRun(t);
  ctNmiSound(t);                                     // C3/09A4, the NMI's second half
  t->frame++;
  return !t->done;
}
