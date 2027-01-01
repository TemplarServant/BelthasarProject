// timing_rule.h - which parts of the timing rule are on (CLAUDE.md, "The zelda3 model"). All of them, in the game: the switches
// CT_ORACLE_*=0 are for measuring without.
#ifndef CT_TIMING_RULE_H
#define CT_TIMING_RULE_H

int menuRuleNmiOnHold(void);    // work done with the NMI on never costs a frame, a menu's
int fieldRuleNmiOnHold(void);   // ...the room's
int fieldRuleIfast(void);       // ...nor moves the beam: the infinitely fast CPU

// Two clocks: a frame is 357,368 master cycles of 262 lines, of which the DRAM's refresh leaves the CPU 346,888.
#define CT_LOAD_FRAME_CYCLES 346888
#define CT_FRAME_MASTER 357368.0
int    cpuFramesWhole(long cpu);      // the frames a stretch of the CPU's work fills...
int    cpuFramesBegun(long cpu);      //   ...or begins
long   cpuOfMaster(long master);      // what the CPU would have done meanwhile (the sound driver's time, charged to a load)
double masterOfCpu(long cpu);
int costBiased(const char* cls, int frame, int v, int floor);   // CT_COSTBIAS: a cost moved, to measure

#endif
