// What main.c shares with the harness files split out of it (docs/ROADMAP.md D8).
#pragma once
#include <stdint.h>
#include <stdlib.h>
#include "snes.h"
#include "room_runner.h"

// Load a LakeSnes savestate (CTLS-wrapped or a raw handleState stream) into a fresh oracle; NULL on failure. The ROM
// it read is returned in *romOut for the caller to free. Defined in main.c.
Snes* ctLoadStateOracle(const char* romPath, const char* statePath, uint8_t** romOut);

// The input-driven lead actor's slot: Down/Up on Y, then Right/Left on X (a wall can block one axis). Defined in main.c.
int ctFindLeadSlot(Snes* s);

// A 24-bit SNES address (or a bare offset below 0x20000) as an index into s->ram (the flat $7E/$7F WRAM); -1 if it is
// not WRAM. Defined in main.c.
int ctWramOff(uint32_t addr);

// signed (speed * |F800[..]|) >> 8 with the sign of the table value (the velocity handler's math). Defined in main.c.
int ctSignedMulShift(int sp, int t);

// Who runs this frame, a flag per object (harness_portrun.c).
void ctRunsThisFrame(uint8_t* cram, uint8_t runs[CT_ROOM_OBJECTS]);

// The ROM the modes read when no --rom is given. Defined in main.c.
extern const char* DEFAULT_ROM;

// ---- Button-script cursor, shared by every drive mode ----
// Grammar: "hexbtn:frames,hexbtn:frames,..." (`--input` / `--btnscript`, and --followtest's "80:60"
// default). Parsed straight off the caller's argv string, with no copy and no length cap: a truncated
// script would feed zero input for the rest of the run, which looks like the game freezing.
typedef struct { const char* p; } CtBtnScript;
static inline int ctBtnNext(CtBtnScript* s, uint16_t* btn, int* frames) {
  if (!s->p || !*s->p) return 0;
  char* q;
  *btn = (uint16_t)strtol(s->p, &q, 16);
  if (q == s->p) { s->p = NULL; return 0; }        // malformed token: stop, never spin
  s->p = q;
  *frames = 1;
  if (*s->p == ':') { *frames = (int)strtol(s->p + 1, &q, 10); s->p = q; }
  if (*s->p == ',') s->p++;
  return 1;
}
