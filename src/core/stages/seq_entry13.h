// seq_entry13.h -- sequence entry 13 (`FF 2D`, scene 343 = loc 157: the developers' room), native. See seq_entry13.c.
#ifndef CT_SEQ_ENTRY13_H
#define CT_SEQ_ENTRY13_H
#include <stdint.h>
#include "seq_race.h"   // CtRaceIo and the shared $C3 machine

// 1 if `operand` is entry 13 (bit 6 clear, as the other story entries). The host reaches it as one of the ending's
// (seq_ending.h CtEndingStage*, which hands it over).
int  CtEntry13StageHas(uint8_t operand);
long CtEntry13StageSetupCycles(void);       // the setup's master cycles, NMI off, the song's upload in them
int  CtEntry13StageOpen(uint8_t* w, uint8_t operand, const CtRaceIo* io);
int  CtEntry13StageFrame(uint8_t* w, uint16_t joy, const CtRaceIo* io);

// What the logic asks of the picture (seq_entry13pic.c implements it); the first four only when the host draws (io->pic).
typedef struct CtEntry13Pic {
  void (*setupA)(CtSeqStagePic* sp, uint8_t* w, const CtRaceIo* io);   // $7E:8EC5-8F7D, before the script
  void (*setupB)(CtSeqStagePic* sp);                                   // $7E:8FA2-8FD2, after it
  void (*cgram)(CtSeqStagePic* sp, const uint8_t* w);                  // $7E:388B
  unsigned (*hook)(CtSeqStagePic* sp, uint8_t* w, unsigned slot, unsigned h, const CtRaceIo* io);   // a vblank hook that draws
  // C3/02DD with a 16-bit A (`*c` the carry): it reads OAM data and STAT77 off the PPU; sp may be NULL (they read 0)
  unsigned (*rng16)(CtSeqStagePic* sp, uint8_t* w, unsigned a, int* c, unsigned x);
} CtEntry13Pic;
extern const CtEntry13Pic g_ctEntry13Pic;

#endif
