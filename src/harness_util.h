// What main.c shares with the harness files split out of it (docs/ROADMAP.md D8).
#pragma once
#include <stdint.h>
#include "snes.h"

// Load a LakeSnes savestate (CTLS-wrapped or a raw handleState stream) into a fresh oracle; NULL on failure. The ROM
// it read is returned in *romOut for the caller to free. Defined in main.c.
Snes* ctLoadStateOracle(const char* romPath, const char* statePath, uint8_t** romOut);
