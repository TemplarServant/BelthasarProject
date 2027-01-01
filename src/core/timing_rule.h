// timing_rule.h - which parts of the timing rule are on (CLAUDE.md, "The zelda3 model"). All of them, in the game: the switches
// CT_ORACLE_*=0 are for measuring without.
#ifndef CT_TIMING_RULE_H
#define CT_TIMING_RULE_H

int menuRuleNmiOnHold(void);    // work done with the NMI on never costs a frame, a menu's
int fieldRuleNmiOnHold(void);   // ...the room's
int fieldRuleIfast(void);       // ...nor moves the beam: the infinitely fast CPU

#define CT_LOAD_FRAME_CYCLES 346888
int costBiased(const char* cls, int frame, int v, int floor);   // CT_COSTBIAS: a cost moved, to measure

#endif
