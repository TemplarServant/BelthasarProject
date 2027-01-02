// seq_entry13pic.c -- the picture of sequence entry 13 (`FF 2D`: the developers' room's fast credits; its logic is
// seq_entry13.c): the text of the credits on BG3 and "The End" on BG1 over entry 4's stars.
// disasm/notes/entry13_fast_credits.md sec. 3.
#include "seq_entry13.h"     // CtEntry13Pic, what the logic asks of this file
#include "seq_endingpic.h"   // the rolling text's hook $9EFC and the overlay's shared ones
#include "seq_entry6pic.h"   // C3/02DD with a 16-bit A
#include "seq_racepic.h"   // the overlay's packets $3691, the DMA $38E7, the tables $36AA and $36CC
#include <string.h>
#include "seq_wram.h"      // CT_SEQ_W16_PUT: the WRAM word helper
#include "seq_ram.h"
#include "battle_ram.h"
#include "world_ram.h"

static void ww(uint8_t* w, unsigned a, unsigned v) { CT_SEQ_W16_PUT(w, a, v); }
static void reg(CtSeqStagePic* sp, uint8_t r, uint8_t v) { CtSeqPicWrite(&sp->p, r, v, 0); }
static void packet(CtSeqStagePic* sp, uint8_t* w, const CtRaceIo* io, unsigned vram, unsigned x) {   // STX $2116 / JSR $3691 / JSL $7E38E7
  sp->vaddr = (uint16_t)vram;
  CtSeqPicUnpack(w, io, x);
  CtSeqPicDma38E7(sp, w);
}

static void setupA(CtSeqStagePic* sp, uint8_t* w, const CtRaceIo* io) {
  ww(w, WR_LZ_DEST_PTR_HI, 0x0000);                                              // 8EC5: bank $7E
  ww(w, SR_COPY_SIZE, 0x0020); CtSeqPicCopy36AA(w, io, 0xA8, 0x2020);       // 8ECB
  ww(w, WR_LZ_DEST_PTR_HI, 0x7F00); ww(w, WR_LZ_DEST_PTR, 0x0200);                       // 8ED9 $89ED: $7F:0200
  w[SR_DMA_DMAP] = 0x01; w[SR_DMA_BBAD] = 0x18; sp->vmain = 0x80;     // 8EDC .. 8EE8
  packet(sp, w, io, 0x6000, 0xD5);                                    // 8EEB
  packet(sp, w, io, 0x4600, 0x33);                                    // 8EFB: the stars' tiles
  sp->vaddr = 0x4000; CtSeqPicUnpack(w, io, 0xAE);                    // 8F0B
  ww(w, BR_LZ_OUTPUT_LENGTH, 0x0200); CtSeqPicDma38E7(sp, w);                      // 8F17 LDX #0200 / STX $0306: its first $200 bytes
  packet(sp, w, io, 0x5000, 0x8D);                                    // 8F21: the letters
  ww(w, WR_LZ_DEST_PTR_HI, 0x0000);                                              // 8F31
  ww(w, SR_COPY_SIZE, 0x0020); CtSeqPicCopy36AA(w, io, 0x39, 0x2120);       // 8F37: the stars' palette
  ww(w, BR_CGRAM_BASE, 0x0000); ww(w, BR_CGRAM_BASE + 2 * 1, 0x77BD); ww(w, BR_CGRAM_BASE + 2 * 2, 0x4631); ww(w, BR_CGRAM_BASE + 2 * 3, 0x1CE7);   // 8F45 $8CB2
  memmove(w + BR_CGRAM_LIVE, w + BR_CGRAM_BASE, 0x200);                             // 8F48 $38AF
  sp->vaddr = 0x4800; sp->vmain = 0x00;                               // 8F4B: the text's map, blank: the low bytes the byte at
  CtSeqStagePicDma(sp, w, 0x08, 0x18, 0x350B, 0x0400);                //   $7E:350B ($90A7) ...
  sp->vaddr = 0x4800; sp->vmain = 0x80;                               // 8F5A
  CtSeqStagePicDma(sp, w, 0x08, 0x19, 0x9E7A, 0x0400);                //   ... the high ones $7E:9E7A's
  CtSeqPicHdma36CC(sp, w, 0x9023);                                    // 8F7A LDY #9023 / JSR $36CC
}

static void setupB(CtSeqStagePic* sp) {                          // (D = $2100)
  reg(sp, 0x0D, 0x90); reg(sp, 0x0D, 0x00); reg(sp, 0x0E, 0x48); reg(sp, 0x0E, 0x00);   // 8FA6: "The End"'s place
  reg(sp, 0x0B, 0x05); reg(sp, 0x0C, 0x04); reg(sp, 0x07, 0x60); reg(sp, 0x09, 0x48);   // 8FB2
  reg(sp, 0x05, 0x01); reg(sp, 0x31, 0x84);                           // 8FC2
  reg(sp, 0x2C, 0x14); reg(sp, 0x2D, 0x00); reg(sp, 0x2E, 0x00); reg(sp, 0x2F, 0x00);   // 8FCA (STX, 16-bit)
}

const CtEntry13Pic g_ctEntry13Pic = { setupA, setupB, CtRacePicCgram, CtEndingPicHook, CtSeqRng02DD16 };
