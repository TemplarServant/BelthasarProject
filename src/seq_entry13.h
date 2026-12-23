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

#endif
