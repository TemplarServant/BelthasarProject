// timing_rule.c - the timing rule's switches (timing_rule.h).
#include "timing_rule.h"
#include <stdlib.h>

// The rule (NMI-on work never costs frames; CLAUDE.md, the zelda3 model): a screen build the menu shell runs with the
// NMI on (C2/8085 has turned it back on) ends inside its frame, however long; only the ROM's own waits (a task's yield,
// C2/821E / C2/822B) cost frames. CT_ORACLE_NMION_HOLD=0 (measurement only) brings back the old one-frame valve on both
// sides. Read once.
int menuRuleNmiOnHold(void) {
  static int v = -1; if (v < 0) { const char* e = getenv("CT_ORACLE_NMION_HOLD"); v = !(e && *e == '0'); } return v;
}

// The same switch for the field host's own transitions (the battle's return, the world's load): read once.
int fieldRuleNmiOnHold(void) { return menuRuleNmiOnHold(); }
// ...and the infinitely fast CPU (on with the rule unless CT_ORACLE_IFAST=0; CLAUDE.md, oracle_logical_frames.md sec. 7): with the
// NMI on, the main thread's work costs no beam time, so whatever it writes after the frame's last wait lands before the
// line-211 IRQ of that picture. Read once.
int fieldRuleIfast(void) {
  static int v = -1;
  if (v < 0) { const char* f = getenv("CT_ORACLE_IFAST"); v = fieldRuleNmiOnHold() && !(f && *f == '0'); }
  return v;
}

int    cpuFramesWhole(long cpu) { return (int)(cpu / CT_LOAD_FRAME_CYCLES); }
int    cpuFramesBegun(long cpu) { return (int)((cpu + CT_LOAD_FRAME_CYCLES - 1) / CT_LOAD_FRAME_CYCLES); }
long   cpuOfMaster(long master) { return (long)((double)master * (double)CT_LOAD_FRAME_CYCLES / CT_FRAME_MASTER); }
double masterOfCpu(long cpu) { return (double)cpu * CT_FRAME_MASTER / CT_LOAD_FRAME_CYCLES; }
