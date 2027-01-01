// seq_screen.c -- the sequence stages' screen: the registers, the memories and the lines' record a stage fills (seq_screen.h).
#include "seq_screen.h"
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

void CtSeqPicReset(CtSeqPic* p) { memset(p, 0, sizeof *p); p->r[0x00] = 0x80; p->mosaicStart = 1; }

void CtSeqPicWrite(CtSeqPic* p, uint8_t adr, uint8_t val, int line) {
  adr &= 0x3F;
  switch (adr) {
    case 0x0D: p->m7[6] = (int16_t)(((val << 8) | p->m7prev) & 0x1FFF); p->m7prev = val;    /* FALLTHROUGH: BG1's too */
    case 0x0F: case 0x11: case 0x13:
      p->hofs[(adr - 0x0D) / 2] = (uint16_t)(((val << 8) | (p->scrollPrev & 0xF8) | (p->scrollPrev2 & 7)) & 0x3FF);
      p->scrollPrev = val; p->scrollPrev2 = val; break;
    case 0x0E: p->m7[7] = (int16_t)(((val << 8) | p->m7prev) & 0x1FFF); p->m7prev = val;    /* FALLTHROUGH */
    case 0x10: case 0x12: case 0x14:
      p->vofs[(adr - 0x0E) / 2] = (uint16_t)(((val << 8) | p->scrollPrev) & 0x3FF);
      p->scrollPrev = val; break;
    case 0x1B: case 0x1C: case 0x1D: case 0x1E: p->m7[adr - 0x1B] = (int16_t)((val << 8) | p->m7prev); p->m7prev = val; break;
    case 0x1F: case 0x20: p->m7[adr - 0x1B] = (int16_t)(((val << 8) | p->m7prev) & 0x1FFF); p->m7prev = val; break;
    case 0x32:
      if (val & 0x20) p->fix[0] = val & 0x1F;
      if (val & 0x40) p->fix[1] = val & 0x1F;
      if (val & 0x80) p->fix[2] = val & 0x1F;
      break;
    case 0x06: p->r[adr] = val; p->mosaicStart = (uint8_t)line; break;
    case 0x02: p->r[adr] = val; p->oamAdr = p->oamAdrWritten = val; p->oamInHigh = p->oamInHighWritten; p->oamSecond = 0; break;
    case 0x03: p->r[adr] = val; p->oamInHigh = p->oamInHighWritten = val & 1; p->oamAdr = p->oamAdrWritten; p->oamSecond = 0; break;
    case 0x04:                                                         // OAM data: the low table a word at a time, then the high
      if (p->oamInHigh) {
        p->highOam[((p->oamAdr & 0x0F) << 1) | p->oamSecond] = val;
        if (p->oamSecond && ++p->oamAdr == 0) p->oamInHigh = 0;
      } else if (!p->oamSecond) p->oamBuffer = val;
      else { p->oam[p->oamAdr] = (uint16_t)((val << 8) | p->oamBuffer); if (++p->oamAdr == 0) p->oamInHigh = 1; }
      p->oamSecond ^= 1;
      break;
    case 0x18: case 0x19: case 0x22: {                                 // the data ports: a stage's native code fills the
      static int said = 0;                                             // arrays itself (no stage measured writes them by HDMA)
      if (!said) { said = 1; fprintf(stderr, "seqpic: a write to the data port $21%02X -- not modelled\n", adr); }
      break;
    }
    default: p->r[adr] = val; break;
  }
}

uint8_t CtSeqPicReg(CtSeqPic* p, uint8_t adr) {
  switch (adr & 0x3F) {
    case 0x38: {                                                       // OAM data: the address the writes and reads share
      uint8_t v;
      if (p->oamInHigh) {
        v = p->highOam[((p->oamAdr & 0x0F) << 1) | p->oamSecond];
        if (p->oamSecond && ++p->oamAdr == 0) p->oamInHigh = 0;
      } else if (!p->oamSecond) v = (uint8_t)p->oam[p->oamAdr];
      else { v = (uint8_t)(p->oam[p->oamAdr] >> 8); if (++p->oamAdr == 0) p->oamInHigh = 1; }
      p->oamSecond ^= 1; p->ppu1OpenBus = v;
      return v;
    }
    case 0x3E: {                                                       // STAT77: the version 1, the open bus' bit 4, the flags
      uint8_t v = (uint8_t)(0x01 | (p->ppu1OpenBus & 0x10) | (p->rangeOver << 6) | (p->timeOver << 7));
      p->ppu1OpenBus = v;
      return v;
    }
  }
  { static int said = 0; if (!said) { said = 1; fprintf(stderr, "seqpic: a read of $21%02X -- not modelled\n", adr & 0x3F); } }
  return 0;
}

// STAT77's flags as the PPU raises them on a line, whatever the mod "No sprite limits" draws: C3/02DD's seed reads them.
static void spriteFlags(CtSeqPic* p, int line) {
  if (p->r[0x00] & 0x80) return;
  const int objSize = p->r[0x01] >> 5;
  uint8_t list[CT_OBJ_LINE];
  int over, slivers = 0;
  const int found = spritesOnLine(p, objSize, oamFirst(p), line, CT_OBJ_LINE, list, &over);
  for (int i = 0; i < found; i++) {
    const int size = spriteSize(p, objSize, list[i]), x = spriteX(p, list[i]);
    for (int col = 0; col < size; col += 8) slivers += sliverShows(col + x);
  }
  if (over) p->rangeOver = 1;                                          // bit 6
  if (slivers > CT_OBJ_SLIVERS) p->timeOver = 1;                       // bit 7
}

// ---- HDMA: the hardware's walk over the stage's tables (the init at the frame's start, a transfer at each line's end) ----
static const uint8_t kBOff[8][4] = { {0,0,0,0}, {0,1,0,1}, {0,0,0,0}, {0,0,1,1}, {0,1,2,3}, {0,1,0,1}, {0,0,0,0}, {0,0,1,1} };
static const uint8_t kLen[8] = { 1, 2, 2, 4, 4, 4, 2, 4 };
typedef struct { uint16_t table, size; uint8_t rep, doTransfer, done; } Walk;

static void hdmaInit(const CtSeqPicHdma ch[8], uint8_t en, Walk* w, CtSeqPicRead rd, void* ctx) {
  for (int i = 0; i < 8; i++) {
    w[i].doTransfer = 0; w[i].done = 0;
    if (!((en >> i) & 1)) continue;
    w[i].table = ch[i].aAdr;
    w[i].rep = rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++);
    if (!w[i].rep) w[i].done = 1;
    if (ch[i].dmap & 0x40) {
      w[i].size = rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++);
      w[i].size |= (uint16_t)(rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++) << 8);
    }
    w[i].doTransfer = 1;
  }
}
static void hdmaRun(CtFrameStageLines* out, const CtSeqPicHdma ch[8], uint8_t en, Walk* w, CtSeqPicRead rd, void* ctx, int line) {
  int any = 0, last = 0;
  for (int i = 0; i < 8; i++) if ((en >> i) & 1) { any = 1; if (!w[i].done) last = i; }
  if (!any) return;
  for (int i = 0; i < 8; i++) {
    if (!((en >> i) & 1) || w[i].done || !w[i].doTransfer) continue;
    int m = ch[i].dmap & 7;
    for (int j = 0; j < kLen[m]; j++) {
      uint8_t v = (ch[i].dmap & 0x40) ? rd(ctx, ((uint32_t)ch[i].indBank << 16) | w[i].size++)
                                      : rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++);
      uint8_t b = (uint8_t)(ch[i].bAdr + kBOff[m][j]);
      if (b < 0x40) { const int k = out->n[line]++; out->reg[line][k] = b; out->val[line][k] = v; }
    }
  }
  for (int i = 0; i < 8; i++) {
    if (!((en >> i) & 1) || w[i].done) continue;
    w[i].rep--;
    w[i].doTransfer = (w[i].rep & 0x80) != 0;
    uint8_t next = rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table);
    if ((w[i].rep & 0x7F) == 0) {
      w[i].rep = next; w[i].table++;
      if (ch[i].dmap & 0x40) {
        if (w[i].rep == 0 && i == last) w[i].size = 0;
        else w[i].size = rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++);
        w[i].size |= (uint16_t)(rd(ctx, ((uint32_t)ch[i].aBank << 16) | w[i].table++) << 8);
      }
      if (!w[i].rep) w[i].done = 1;
      w[i].doTransfer = 1;
    }
  }
}
// The tables, read once: nothing after this reads the WRAM. HDMA cannot write it, so what one line's transfer hands out does not
// depend on the lines before having been drawn.
void CtSeqPicLinesFill(CtFrameStageLines* out, const CtSeqPicHdma ch[8], uint8_t en, CtSeqPicRead rd, void* ctx) {
  Walk w[8];
  memset(w, 0, sizeof w); memset(out->n, 0, sizeof out->n);
  hdmaInit(ch, en, w, rd, ctx);
  for (int line = 0; line <= 224; line++) hdmaRun(out, ch, en, w, rd, ctx, line);
}
// One line's transfer, from the record.
static void lineWrites(CtSeqPic* p, const CtFrameStageLines* t, int line) {
  for (int k = 0; k < t->n[line]; k++) CtSeqPicWrite(p, t->reg[line][k], t->val[line][k], line);
}

static void recLine(const CtSeqPic* p, CtSeqPicRecLine* q) {
  memcpy(q->r, p->r, sizeof p->r); memcpy(q->hofs, p->hofs, sizeof p->hofs);
  memcpy(q->vofs, p->vofs, sizeof p->vofs); memcpy(q->m7, p->m7, sizeof p->m7);
  memcpy(q->fix, p->fix, sizeof p->fix); q->mosaicStart = p->mosaicStart; q->oamAdr = p->oamAdr;
}
void CtSeqPicStep(CtSeqPic* p, const CtFrameStageLines* t, CtSeqPicWalked* walked) {
  walked->blankFrom = 224;
  p->mosaicStart = 1;                                                  // (the frame's start: a vblank write counts from line 1)
  p->rangeOver = p->timeOver = 0;                                      // (and the sprite flags cleared: ppu.c handleFrameStart)
  recLine(p, &walked->line[0]);
  if (t) lineWrites(p, t, 0);
  for (int line = 1; line <= 224; line++) {
    spriteFlags(p, line - 1);
    recLine(p, &walked->line[line]);
    if (t) lineWrites(p, t, line);
  }
  if (!(p->r[0x00] & 0x80)) { p->oamAdr = p->oamAdrWritten; p->oamInHigh = p->oamInHighWritten; p->oamSecond = 0; }   // the vblank
}

// ---- A stage's data ports ----
static void vramPortWrite(CtSeqStagePic* sp, int high, uint8_t v) {
  if (sp->vmain & 0x0C) {
    static int said = 0;
    if (!said) { said = 1; fprintf(stderr, "seqpic: VMAIN $%02X remaps the VRAM address -- not modelled\n", sp->vmain); }
  }
  unsigned a = sp->vaddr & 0x7FFF;
  if (high) sp->p.vram[a] = (uint16_t)((sp->p.vram[a] & 0x00FF) | (v << 8));
  else sp->p.vram[a] = (uint16_t)((sp->p.vram[a] & 0xFF00) | v);
  int inc = (sp->vmain & 3) == 0 ? 1 : (sp->vmain & 3) == 1 ? 32 : 128;
  if (((sp->vmain & 0x80) != 0) == high) sp->vaddr = (uint16_t)(sp->vaddr + inc);
}
void CtSeqStagePicVramWrite(CtSeqStagePic* sp, int high, uint8_t v) { vramPortWrite(sp, high, v); }
void CtSeqStagePicDma(CtSeqStagePic* sp, const uint8_t* w, uint8_t dmap, uint8_t bbad, uint32_t src, unsigned n) {
  int mode = dmap & 7, fixed = (dmap & 0x08) != 0, step = (dmap & 0x10) ? -1 : 1;
  unsigned oamAdr = 0, second = 0; uint8_t buf = 0;                  // ($2102 = 0 and $2121 written just before, in every stage)
  for (unsigned i = 0, j = 0; i < n; i++, j = (j + 1) % kLen[mode]) {
    uint8_t v = w[src & 0x1FFFF];
    if (!fixed) src = (src & 0x10000) | ((src + (unsigned)step) & 0xFFFF);
    uint8_t b = (uint8_t)(bbad + kBOff[mode][j]);
    if (b == 0x18 || b == 0x19) vramPortWrite(sp, b == 0x19, v);
    else if (b == 0x22) {                                              // CGRAM: the low byte buffered, the pair on the high
      if (!second) buf = v; else sp->p.cgram[sp->cgadd++] = (uint16_t)((v << 8) | buf);
      second ^= 1;
    } else if (b == 0x04) {                                            // OAM: 256 words, then the 32 bytes of the high table
      CtSeqPicWrite(&sp->p, 0x04, v, 0);                                // (through the OAM address the stage set)
    } else {
      static int said = 0;
      if (!said) { said = 1; fprintf(stderr, "seqpic: a DMA to $21%02X -- not modelled\n", b); }
    }
  }
}
// $2139: the word the read buffer holds (filled when $2116/$2117 were written), then the buffer refilled from the port's address
// and the address stepped -- with VMAIN bit 7 clear, as on the low byte (ppu.c `case 0x39`). A DMA of mode 0 from $2139 reads the
// low byte n times, the first word twice.
void CtSeqStagePicVramRead(CtSeqStagePic* sp, uint8_t* w, uint32_t dst, unsigned n) {
  uint16_t bufw = sp->p.vram[sp->vaddr & 0x7FFF];
  int inc = (sp->vmain & 3) == 0 ? 1 : (sp->vmain & 3) == 1 ? 32 : 128;
  for (unsigned i = 0; i < n; i++) {
    w[(dst + i) & 0x1FFFF] = (uint8_t)bufw;
    if (!(sp->vmain & 0x80)) { bufw = sp->p.vram[sp->vaddr & 0x7FFF]; sp->vaddr = (uint16_t)(sp->vaddr + inc); }
  }
}
void CtSeqStagePicVramReadWords(CtSeqStagePic* sp, uint8_t* w, uint32_t dst, unsigned n) {
  uint16_t bufw = sp->p.vram[sp->vaddr & 0x7FFF];
  int inc = (sp->vmain & 3) == 0 ? 1 : (sp->vmain & 3) == 1 ? 32 : 128;
  for (unsigned i = 0; i < n; i++) {
    int hi = (int)(i & 1);
    w[(dst + i) & 0x1FFFF] = (uint8_t)(hi ? bufw >> 8 : bufw);
    if (hi == ((sp->vmain & 0x80) != 0)) { bufw = sp->p.vram[sp->vaddr & 0x7FFF]; sp->vaddr = (uint16_t)(sp->vaddr + inc); }
  }
}
static uint8_t stageRead(void* ctx, uint32_t adr) {
  const uint8_t* w = (const uint8_t*)ctx;
  uint8_t bank = (uint8_t)(adr >> 16);
  return w[(((uint32_t)bank & 1) << 16) | (adr & 0xFFFF)];
}
// CT_STAGELINES=1: how many frames were stepped from records the tables no longer give once the step is done (somebody wrote
// them meanwhile: the moment of the reading would matter), and how many from other records than the frame before (what reading
// them a frame early would get wrong).
static int linesSame(const CtFrameStageLines* a, const CtFrameStageLines* b) {
  if (memcmp(a->n, b->n, sizeof a->n)) return 0;
  for (int y = 0; y <= 224; y++) if (memcmp(a->reg[y], b->reg[y], a->n[y]) || memcmp(a->val[y], b->val[y], a->n[y])) return 0;
  return 1;
}
static long ckFrames, ckLate, ckMoved, ckWrites; static int ckMost;
static void linesTotals(void) {
  printf("stagelines: %ld frames, %ld writes (%d on a line at most), %ld frames whose tables changed under the picture, %ld unlike the frame before\n",
         ckFrames, ckWrites, ckMost, ckLate, ckMoved);
}
static int linesCheckOn(void) {
  static int on = -1;
  if (on < 0) { on = getenv("CT_STAGELINES") != NULL; if (on) atexit(linesTotals); }
  return on;
}
static void linesCheck(const CtSeqStagePic* sp, const uint8_t* w) {
  static CtFrameStageLines now, last;
  CtSeqPicLinesFill(&now, sp->ch, sp->hdmaen, stageRead, (void*)w);
  ckFrames++; ckLate += !linesSame(&now, &sp->lines); ckMoved += !linesSame(&last, &sp->lines);
  for (int y = 0; y <= 224; y++) { ckWrites += sp->lines.n[y]; if (sp->lines.n[y] > ckMost) ckMost = sp->lines.n[y]; }
  last = sp->lines;
}
void CtSeqStagePicStep(CtSeqStagePic* sp, const uint8_t* w) {
  CtSeqPicLinesFill(&sp->lines, sp->ch, sp->hdmaen, stageRead, (void*)w);
  CtSeqPicStep(&sp->p, &sp->lines, &sp->walked);
  if (linesCheckOn()) linesCheck(sp, w);
}
