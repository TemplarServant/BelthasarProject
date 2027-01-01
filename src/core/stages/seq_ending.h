// seq_ending.h -- the ending's $C3 stage (sequence entries 10, 11, 14, 15: `FF 2A` / `FF 2B` / `FF 2E` / `FF 2F`), native.
// See seq_ending.c. Entry 13 (`FF 2D`), an ending with a setup of its own, is opened and run through here too (seq_entry13.c).
#ifndef CT_SEQ_ENDING_H
#define CT_SEQ_ENDING_H
#include <stdint.h>
#include "seq_race.h"   // CtRaceIo and the shared $C3 machine (CtSeqStageBegin / CtSeqStageNmiHooks / CtSeqScript)

// 1 if `operand` (the `FF` op's byte, $0384) is one of the ending's entries -- 10, 11, 14 or 15 ($7E:3043's table points all
// four at $7E:8538), or 13 ($7E:8EA8) -- called from the story (bit 6 clear).
int CtEndingStageHas(uint8_t operand);

// The setup's own cost in master cycles, NMI off (`CT_CALLROM_NONMI=1 ct.exe --callrom 7E8538 --pokewram 0384=<op>` from the
// cartridge inside `FF 2B`'s opening, saves/ending_re: the overlay in WRAM): it includes page A's first run and the inline
// picture loads it makes (8790 / 87CC). 0 for an operand that is not the ending's.
long CtEndingStageSetupCycles(uint8_t operand);

// The stage's logic: C3:0000 + $7E:3000 + the setup $7E:8538 up to the main loop (the overlay, the common init,
// the entry's two script pages and its credits pointer, the brightness shadows, page A run once, the first NMI); one NMI a
// frame (`joy` = the $4218 word, as CtRaceStageFrame); the teardown. The song is the field's (bit 5): the scripts wait on its
// markers through io->port. Open returns -1 for what it does not port. Frame returns 1 once the stage ENDs (`FF 2B`'s fade,
// $7E:34E3), 2 on the soft reset (`FF 2E`/`FF 2F` end on "The End" with $0396 = 0: the player resets), else 0.
int  CtEndingStageOpen(uint8_t* w, uint8_t operand, const CtRaceIo* io);
int  CtEndingStageFrame(uint8_t* w, uint16_t joy, const CtRaceIo* io);
void CtEndingStageClose(uint8_t* w, const CtRaceIo* io);
// $7E:33D6 -- the signed product `$F0` x `$F2` into `$F4-$F7` on the direct page `d` (the overlay's; the picture's hooks use it).
void CtSeqMul33D6(uint8_t* w, unsigned d);
// The last screens' tasks entry 13 runs too: $7E:9E7B, the rolling text (returns what its slot holds afterwards), and $7E:37FA, the
// object slots.
unsigned CtEndingTask9E7B(uint8_t* w, unsigned t, const CtRaceIo* io);
void CtEndingTask37FA(uint8_t* w, const CtRaceIo* io);

#endif
