// The words of the enemies' scripts, by name (battle_ai.c; disasm/notes/battle_ai_interp.md). The numbers are the ROM's.
#ifndef CT_AI_OPS_H
#define CT_AI_OPS_H

// A condition (the table C1/B80D; aiCond). +n is the byte n after it.
enum {
  AIC_ALWAYS = 0x00,                   // holds always; no operands used
  AIC_HP_HALF_OR_LESS = 0x01,          // a target of list +1 has HP at or below half its maximum
  AIC_SIDE_HAS_STATUS = 0x02,          // someone of side +1 (0 PCs, else enemies) has all bits +3 in status byte block+$1D+(+2)
  AIC_TARGET_IS_ID = 0x03,             // a target of list +1 has the roster id +2
  AIC_ENEMY_ID_STANDING = 0x04,        // enemy id +2 is standing (+3 = 0) or is not (+3 != 0)
  AIC_ENEMY_COUNT_AT_MOST = 0x05,      // at most +1 enemies are standing and not hidden
  AIC_BATTLE_TIME_AT_LEAST = 0x06,     // the 24-bit battle frame counter $96F1 is at least +1..+3
  AIC_SLOT_COUNTER_AT_LEAST = 0x07,    // the enemy's own AI counter $B320 is >= +1, or <= +1 when +2 = 1
  AIC_HP_AT_MOST = 0x08,               // a target of list +1 has HP at or below the word +2/+3
  AIC_STAT_AT_LEAST = 0x09,            // a target of list +1 has its battle block byte +2 at or above +3
  AIC_STAT_HAS_ANY_BIT = 0x0A,         // one target of list +1 has any of bits +3 set in its battle block byte +2
  AIC_STAT_AT_MOST = 0x0B,             // a target of list +1 has its battle block byte +2 at or below +3
  AIC_TARGET_WITHIN_32 = 0x0C,         // target +1 is within 32 px of this enemy (+2 = 0) or beyond (+2 != 0)
  AIC_TARGET_SAME_ROW = 0x0D,          // targets of list +1 whose foot Y is within 32 px of this enemy's; +2 inverts the last test
  AIC_TARGET_BELOW_OR_RIGHT = 0x0E,    // targets of list +1 that this enemy is above (+3 = 0) or left of (+3 = 1); +2 inverts
  AIC_PATH_CLEAR = 0x0F,               // path test to target +1 (+3 its setting, +2 inverts); not ported, no script uses it
  AIC_SELF_SCREEN_AREA = 0x10,         // +3/+2 pick the area this enemy stands in: 0/0 Y>=80, 0/x Y<80, x/x X>=B0, x/0 X<50 (hex)
  AIC_HIT_BY_TECH = 0x11,              // last hit's kind nibble is 40 tech (+1 = 0) or 50 (+1 = 1); +3 inverts
  AIC_HIT_BY_TECH_ID = 0x12,           // last hit's kind (+1, as 11) and action id (+2) both match; +3: both differ
  AIC_HIT_BY_FLAG_10 = 0x13,           // bit 4 of the last-hit record's first byte equals +1 bit 0; +3 inverts
  AIC_HIT_BY_CHARACTER = 0x14,         // last hitter's staged id is +1 (+2 = +3 = 0, bit 4 clear); other +2/+3 arms are ROM quirks
  AIC_HIT_BY_ELEMENT = 0x15,           // the last hit's element byte has all bits of +1; +3 inverts
  AIC_ALWAYS_16 = 0x16,                // holds always, same as 00
  AIC_CHANCE = 0x17,                   // a roll of 0..99 is below +1
  AIC_STAT_EQUALS = 0x18,              // a target of list +2 has its battle block byte +3 equal to +1
  AIC_ALWAYS_19 = 0x19,                // holds always, same as 00
  AIC_NO_OTHER_ID_STANDING = 0x1A,     // no enemy of an id other than +1 stands; +3 != 0 wants one; +2 != 0 skips self and makes 'none found' fail)
  AIC_PC_COUNT_AT_MOST = 0x1B,         // at most +1 PCs are on the roster
  AIC_CHARACTER_IN_PARTY = 0x1C,       // value of +1 among the PCs' staged ids (+2 = 1: even if down; +3 = 1: absent); walk goes on
  AIC_TARGET_GONE = 0x1D,              // target +1, read as an enemy slot, is gone (+3 != 0) or present (+3 = 0)
  AIC_ALWAYS_THEN_GO_ON = 0x1E,        // commits the section, then marks failure so the walk goes on to the next section
  AIC_TARGET_WITHIN_48 = 0x1F,         // target +1 is within 48 px of this enemy (+2 = 0) or beyond (+2 != 0)
  AIC_SELF_DYING = 0x20,               // this enemy is marked dying ($AEB3,slot); opens the death counters
  AIC_SELF_HIDDEN = 0x21,              // this enemy's hidden flags $AF15,slot are not zero
  AIC_TARGET_ATB_RELOAD_BELOW = 0x22,  // target +1's ATB reload $B158 is below +2 (+3 = 0) or at least +2 (+3 != 0)
  AIC_STAT_EQUALS_23 = 0x23,           // same handler and operands as 18
  AIC_STAT_EQUALS_24 = 0x24,           // same handler and operands as 18
  AIC_STAT_EQUALS_25 = 0x25,           // same handler and operands as 18
  AIC_STAT_EQUALS_26 = 0x26,           // same handler and operands as 18
  AIC_STAT_EQUALS_27 = 0x27,           // same handler and operands as 18
  AIC_STAT_EQUALS_28 = 0x28,           // same handler and operands as 18
};

// An action when the enemy chooses it (the table C1/B85F; aiEvalOp).
enum {
  AIE_MOVE = 0x00,              // eval: resolve target +2 and arm the walk with mode +3
  AIE_ATTACK = 0x01,            // eval: pick one target from +2 and arm the walk with mode +3; no target: try the next section
  AIE_TECH = 0x02,              // eval: pick one target from +2 and store it in $B16E; no target: try the next section
  AIE_NOP_03 = 0x03,            // eval: nothing (RTS)
  AIE_RANDOM_ENTRY = 0x04,      // eval: one roll picks one of the four entries that follow, a quarter each
  AIE_RUN_ENTRIES = 0x05,       // eval: nothing (RTS)
  AIE_NOP_06 = 0x06,            // eval: nothing (RTS)
  AIE_TRANSFORM = 0x07,         // eval: accept the entry (clears $AF24)
  AIE_NOP_08 = 0x08,            // eval: nothing (RTS)
  AIE_LEAVE = 0x09,             // eval: read the leaving animation +1 into $AEE4
  AIE_DIE = 0x0A,               // eval: nothing (RTS)
  AIE_SET_STAT = 0x0B,          // eval: accept the entry (clears $AF24)
  AIE_ADD_STAT = 0x0C,          // eval: nothing (RTS)
  AIE_UPDATE_AI_STATE = 0x0D,   // eval: nothing (RTS)
  AIE_NOP_0E = 0x0E,            // eval: nothing (RTS)
  AIE_MESSAGE = 0x0F,           // eval: nothing (RTS)
  AIE_REVIVE = 0x10,            // eval: count the fallen enemies that can return; none: try the next section
  AIE_SET_STATS = 0x11,         // eval: accept the entry (clears $AF24)
  AIE_SET_STATS_TECH = 0x12,    // eval: accept the entry (clears $AF24); stores no target
  AIE_ADD_ATB_RELOAD = 0x13,    // eval: accept the entry (clears $AF24)
  AIE_ADD_STATS = 0x14,         // eval: accept the entry (clears $AF24)
  AIE_ADD_STATS_TECH = 0x15,    // eval: accept the entry (clears $AF24); stores no target
  AIE_REVIVE_SET_STATS = 0x16,  // eval: same handler as 10: needs a fallen enemy that can return
};

// The same action when the enemy's turn plays it (the table C1/B88D; aiTurnOp).
enum {
  AIT_MOVE = 0x00,              // turn: the move costs the turn, no action
  AIT_ATTACK = 0x01,            // turn: blow on the stored target; +1 = 1 uses the enemy's own attack record (block +$1B)
  AIT_TECH = 0x02,              // turn: tech +1 on the stored target, co-actors +3/+4, name +5
  AIT_NOP_03 = 0x03,            // turn: nothing (RTS, verdict left as it was)
  AIT_RANDOM_ENTRY = 0x04,      // turn: nothing (RTS); the eval already moved the pointer to the picked entry
  AIT_RUN_ENTRIES = 0x05,       // turn: run the next +1 entries through the commit's tail; not ported, no script uses it
  AIT_NOP_06 = 0x06,            // turn: nothing (RTS, verdict left as it was)
  AIT_TRANSFORM = 0x07,         // turn: swap places with the hidden enemy id +1, animation +2; +3 = 0 carries the HP over
  AIT_NOP_08 = 0x08,            // turn: nothing (RTS, verdict left as it was)
  AIT_LEAVE = 0x09,             // turn: the enemy leaves the fight with animation +1
  AIT_DIE = 0x0A,               // turn: the enemy dies, HP 0, animation +1, message +2
  AIT_SET_STAT = 0x0B,          // turn: own battle block byte +1 := +2 (ORed when +3 != 0), message +4
  AIT_ADD_STAT = 0x0C,          // turn: own battle block byte +1 raised by +2 (bit 7: lowered), clamped; message +3
  AIT_UPDATE_AI_STATE = 0x0D,   // turn: bit of +1: 40 counter 0, 04 counter + 1, 08 battle time 0, 20/02 status bit off/on; message +2
  AIT_NOP_0E = 0x0E,            // turn: nothing (RTS, verdict left as it was)
  AIT_MESSAGE = 0x0F,           // turn: show message +1
  AIT_REVIVE = 0x10,            // turn: fallen enemies return with HP by +1 (1 half, 2 quarter, 3 one), animation +2, message +3
  AIT_SET_STATS = 0x11,         // turn: four (offset, value) pairs +1..+8 set in the own battle block, message +9
  AIT_SET_STATS_TECH = 0x12,    // turn: five (offset, value) pairs +5..+E set in the own block, then tech +1; message +F
  AIT_ADD_ATB_RELOAD = 0x13,    // turn: target +1's ATB reload raised by +2 (bit 7: lowered), clamped
  AIT_ADD_STATS = 0x14,         // turn: four (offset, change) pairs +1..+8 applied clamped to the own block, message +9
  AIT_ADD_STATS_TECH = 0x15,    // turn: five (offset, change) pairs +5..+E applied clamped, then tech +1; message +F
  AIT_REVIVE_SET_STATS = 0x16,  // turn: four (offset, value) pairs +3..+A, then revive as 10 (HP mode read from +9); message +B
};

// A list of targets (the table C1/B8BB; battleAiResolveList).
enum {
  AIL_NONE = 0x00,                        // writes no list at all, not even the count
  AIL_PCS = 0x01,                         // every living PC
  AIL_EVERYONE = 0x02,                    // every living combatant, PCs then enemies
  AIL_SELF = 0x03,                        // the enemy itself
  AIL_LAST_ATTACKER = 0x04,               // the seat that last hit this enemy ($B19E low nibble)
  AIL_RANDOM_PC = 0x05,                   // a random living PC
  AIL_NEAREST_PC = 0x06,                  // the nearest living PC
  AIL_FARTHEST_PC = 0x07,                 // the farthest living PC
  AIL_LOWEST_HP_PC = 0x08,                // the living PC with the lowest HP (seat 0 is only the default)
  AIL_PC_STATUS_1D = 0x09,                // one living PC with any bit set in block byte +$1D
  AIL_PC_STATUS_1E = 0x0A,                // one living PC with any bit set in block byte +$1E
  AIL_PC_STATUS_1F = 0x0B,                // one living PC with any bit set in block byte +$1F
  AIL_PC_STATUS_20 = 0x0C,                // one living PC with any bit set in block byte +$20
  AIL_PC_STATUS_21 = 0x0D,                // one living PC with any bit set in block byte +$21
  AIL_PC_ASLEEP = 0x0E,                   // one living PC with sleep (+$1E bit 1)
  AIL_PC_STOPPED = 0x0F,                  // one living PC with stop (+$1E bit 7)
  AIL_PC_CONFUSED = 0x10,                 // one living PC with chaos (+$1E bit 2)
  AIL_PC_PROTECTED = 0x11,                // one living PC with Protect (+$21 bit 2)
  AIL_PC_MAGIC_WALL = 0x12,               // one living PC with Magic Wall (+$21 bit 6)
  AIL_PC_STATUS_20_BIT4 = 0x13,           // one living PC with block byte +$20 bit 4 set
  AIL_PC_BLOCK_01_BIT3 = 0x14,            // one living PC with block byte +$01 bit 3 set
  AIL_OTHER_ENEMIES = 0x15,               // every living enemy but itself
  AIL_ENEMIES = 0x16,                     // every living enemy
  AIL_NEAREST_OTHER_ENEMY = 0x17,         // the nearest other enemy
  AIL_FARTHEST_ENEMY = 0x18,              // the farthest enemy; none when that is itself
  AIL_LOWEST_HP_ENEMY = 0x19,             // the living enemy with the lowest HP, itself included
  AIL_OTHER_ENEMY_STATUS_1D = 0x1A,       // one other enemy with any bit set in block byte +$1D
  AIL_ENEMY_STATUS_1D = 0x1B,             // one enemy, itself included, with any bit set in block byte +$1D
  AIL_OTHER_ENEMY_STATUS_1E = 0x1C,       // one other enemy with any bit set in block byte +$1E
  AIL_ENEMY_STATUS_1E = 0x1D,             // one enemy, itself included, with any bit set in block byte +$1E
  AIL_OTHER_ENEMY_STATUS_1F = 0x1E,       // one other enemy with any bit set in block byte +$1F
  AIL_ENEMY_STATUS_1F = 0x1F,             // one enemy, itself included, with any bit set in block byte +$1F; the ROM's scan index bug
  AIL_OTHER_ENEMY_ASLEEP = 0x20,          // one other enemy with sleep (+$1E bit 1)
  AIL_OTHER_ENEMY_STOPPED = 0x21,         // one other enemy with stop (+$1E bit 7)
  AIL_OTHER_ENEMY_CONFUSED = 0x22,        // one other enemy with chaos (+$1E bit 2)
  AIL_OTHER_ENEMY_MAGIC_WALL = 0x23,      // one other enemy with Magic Wall (+$21 bit 6)
  AIL_OTHER_ENEMY_STATUS_1D_BIT1 = 0x24,  // one other enemy with block byte +$1D bit 1 set (the bit turn op 0D's 02/20 turns on/off)
  AIL_OTHER_ENEMY_BLOCK_19_BIT0 = 0x25,   // one other enemy with block byte +$19 (class mask) bit 0 set
  AIL_LOWEST_HP_OTHER_ENEMY = 0x26,       // the living enemy with the lowest HP but the actor
  AIL_ENEMY_SLOT_0 = 0x27,                // fixed enemy slot 0 (seat 3), no presence test
  AIL_ENEMY_SLOT_1 = 0x28,                // fixed enemy slot 1 (seat 4), no presence test
  AIL_ENEMY_SLOT_2 = 0x29,                // fixed enemy slot 2 (seat 5), no presence test
  AIL_ENEMY_SLOT_3 = 0x2A,                // fixed enemy slot 3 (seat 6), no presence test
  AIL_ENEMY_SLOT_4 = 0x2B,                // fixed enemy slot 4 (seat 7), no presence test
  AIL_ENEMY_SLOT_5 = 0x2C,                // fixed enemy slot 5 (seat 8), no presence test
  AIL_ENEMY_SLOT_6 = 0x2D,                // fixed enemy slot 6 (seat 9), no presence test
  AIL_ENEMY_SLOT_7 = 0x2E,                // fixed enemy slot 7 (seat 10), no presence test
  AIL_RANDOM_HIDDEN_ENEMY = 0x2F,         // a random hidden enemy, as a slot number 0..7 and not a seat
  AIL_SEAT_0 = 0x30,                      // the fixed value 0, no presence test
  AIL_SEAT_1 = 0x31,                      // the fixed value 1, no presence test
  AIL_SEAT_2 = 0x32,                      // the fixed value 2, no presence test
  AIL_SEAT_3 = 0x33,                      // the fixed value 3, no presence test
  AIL_SEAT_4 = 0x34,                      // the fixed value 4, no presence test
  AIL_SEAT_5 = 0x35,                      // the fixed value 5, no presence test
  AIL_SEAT_6 = 0x36,                      // the fixed value 6, no presence test
  AIL_HIGHEST_HP_PC = 0x37,               // the PC with the highest HP, no presence or life test
  AIL_RANDOM_OTHER_ENEMY = 0x38,          // a random other living enemy
};

#endif
