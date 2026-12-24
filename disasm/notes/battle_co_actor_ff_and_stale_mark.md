# Three battle differences that change nothing (2026-12-24)

Read on the ROM and its AI scripts (CC/8B08, all 256 ids, both halves of each script), with the rule's cartridge where a
run is named. Nothing in the engine changed.

## 1. Op 06 on the track of a co-actor that is FF

C1/4EA2 on tracks 1 and 2 takes the combatant from `$A014,X`. With FF it uses its latch at `$A150 + FF` = `$A24F` and
its wait at `$A124 + FF` = `$A223`; the port has no combatant there and goes on.

**One fight does this in play.** Lavos's copy of the Giga Gaia (scene 1D3) has the hands 14 and 18. 14's turn is `02 B1
2B`, a help to 18. 18's counter asks `12 01 B1` (the last hit was action B1, high nibble 5: B1's record CC/6FCB has 50)
and casts `02 3F 05 00 00 B1`: its co-actor operand is 00, so C1/9A85 leaves `$AE97` = FF. D3, the Giga Gaia's own hand,
has the same section with 2B, its partner. Tech 3F's track 1 runs op 06 twice.

`battle_sim.py fight 14,18` with no script poke (the party's HP alone is raised), rule's cartridge against the port:

| | cartridge | port |
|---|---|---|
| 14's B1 | f355-f379 | f355-f379 |
| 18's 3F, `$A014` = 07 FF FF 00 01 | f392-f797 | f392-f797 |
| the first op 06, f421 | arms combatant FF: `$A223` = 01, `$A24F` = 01, `$A2E6` = `$A2FC` = 1C | nothing |
| the track afterwards | waits on `$A223`, which stays 01 | goes on |
| pictures with no match on the other side | 0 of 951 | |

The waiting track holds nobody: the action ends with the hand's own track, on the same frame. Of the stray bytes,
`$A223` is the high byte of effect object 1's animation base, which that object's next arm writes again (C1/4DFD); 3F
does not use the object. The same bytes appear when 5A is made to cast 3F, and when 09 is made to cast 5B with no
partner (f375-f842 on both sides). Left as it is.

**No other entry leaves FF.** 21 techs have a track 1 or 2 that runs 03-06, and 40 script entries cast one of them:

| co-actor operand | resolver | can it be FF |
|---|---|---|
| 27-2E | a fixed seat 3..A (C1/AAAB-AB02) | no |
| 06, 08 | a character | no: with none standing the fight is over |
| 17, 18 | the nearest / farthest OTHER enemy (C1/A709, C1/A737) | yes, when the enemy is alone |
| 00 | none (C1/9A85 `BEQ`) | yes: 18's, above, is the only one |

| ids with 17 or 18 | the entry's condition | why it is never FF |
|---|---|---|
| 52, 6D, 70, 79 | 03: the same resolver's enemy has a given id | that enemy exists, and the entry finds the same seat |
| 7A | 1F: the distance to that enemy | C1/9768 fails on an empty list |
| F8 | 05 with 04 | the section before it, 05 with 01, takes the enemy that is alone |
| 09 | 13 with 01: the last hit's record has bit 4 | only an enemy's action has that bit (CC/6FCB = 50, CC/88CB = 10; every character's CC/1BED is 40), so another enemy has just acted; alone, its own turn is F1 (40) |

F8 counts with `$AF02` and searches with `$5E4A`, two marks. Run on both sides: two F8, one felled by Cyclone. The other
counters with tech 18 (`05 01`), so the count is already down when the counter is decided.

## 2. A living enemy with the mark of death

`$AEB0,X` is set at the compute (C1/DDF7: the damage meets the HP). The question was whether the HP can rise between
that and the scan CF/FE20, which would take a living enemy out of the target lists. It cannot in play:

- **Inside the action.** C1/EC7F subtracts three slots from the HP at once, and the mark looks at one. But C1/D6F0
  clears `$AEB2..$AEBA` before each of a technique's effects, so only the LAST effect's mark lives. For the enemy to
  survive it an earlier effect must heal him, and an effect heals only by absorption (C1/EF39, `$B1FC` bit 6). Every
  technique with two or three damage effects uses one element for all of them (+3 of its record) and either all of its
  effects pass through C1/EF39 or none does: the last one is absorbed as well, and C1/DD83 leaves before the mark. No
  weapon's own effect (13 selectors) is one of the element routines. Techs 07 and 30 (several hits) have one target and
  subtract the sum. An enemy's action has one effect. A slot with flag 20 clears the mark with itself (C1/EC39-EC74).
- **During the animation** nothing else writes an enemy's HP: poison and the other timers are the main loop's.
- **Between the close and the scan** only counters run. No counter revives (ops 10 and 16 are in the turns of C2, D1,
  D4, E7 and EF alone), none writes the HP's bytes (the offsets of 0B, 0C, 11, 12 and 14 are +37 to +42), and the
  counters that heal (0A, 0F, AD, DA; techs 01 and 7E) aim at the last attacker or the caster, not at a felled enemy.
  The death counters (condition 20) cast damage or status only; 1B's transformation leaves its seat, and nothing changes
  back into 1B.
- **Later** C1/8472-847B clears every mark on each odd pass, before any turn.

The case of 2026-12-22 (GATO) needs its poke: HP written by hand after the compute.

## 3. `$AEB2` on the victory's frame

The cartridge clears it at the end of the scan (C1/AC81, f1975), the port leaves 01. Its readers are C1/AC5E, after an
action, and C1/B7C9 / B7E5, after their own `STZ` (C1/B773, B7DC). Past the victory no action runs, and the next fight's
start clears it (FD/B79D). During a fight C1/8474 (every odd pass) and C1/D6F0 clear it on the ROM. The port's one reader
(`battleKilledLatchAC5E`) acts only on marks, and every store of a mark sets `$AEB2` too, so a stale 01 changes nothing.
