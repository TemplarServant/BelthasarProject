# The endings' scenes no other check had, from a poked counter

2026-12-24, issue #36 (endings_inventory.md). **This proves the scenes, not the way to them.** No file was played to any of these
endings here: both sides start in scene 052, three frames after `saves/ending_re/ending_052_f1745` (recipe `lg_end_core_defeated`),
with the story's counter `$7F0000` and the flags the ending asks for written by hand, as `tools/endings_cmp.py` does. From
there each side chooses the ending, loads, walks and plays alone, on one pad. What a real file's other flags would change is not
seen.

Tool: `tools/ending_rooms_cmp.py <case>`. Every frame, against the cartridge under the rule: the picture (256x224), the location,
who has control (`$011F`), every object's place (`$1800` / `$1880`), the roster (`$2980`) and the story's flags (`$7F0000-$7F01FF`).

## 1. The cases

| case | poked | scenes, in order |
|---|---|---|
| `17b` | `$7F0000` = 00 | 17B and its nine rooms (187 152 155 156 154 153 186 17A 157), walked, with their talks and questions |
| `k` | 27 (`$7F006E` = 5 is the story's own) | 008 1B7 005 04F 057: Marle walked out to 04F |
| `e` | 8D, `$7F006E` = 0 | 10F 002 10F 001 10F 00C 10F 0FC 10F 10E 10F |
| `b2` | D4, `$7F006D` = 8D, `$7F006F` = 0F, the party 2 5 1 | 054, the fair 050 / 051 walked, 056 |
| `b4` | the same with `$7F006D` = 0D; from the cartridge's f10700 | 051 (`FF 2B`) 02D 105 059 05A 056 |
| `b4-end` | the same, from f19700 | 059 05A (`FF 2F`) 056 058 |

For `b4` and `b4-end` the cartridge alone plays the pad up to that frame, and both sides start from its state: up to 051 the two
variants are `b2`'s walk.

## 2. The result

| case | scene visits | picture, frames identical | state, passes identical | frames with control (walking) |
|---|---|---|---|---|
| `17b` | 25 | 14460/14460 | 12014/12015 | 10798 (10019) |
| `k` | 6 | 5600/5600 | 4950/4951 | 1209 (1060) |
| `e` | 12 | 17500/17500 | 17172/17179 | 7 (0) |
| `b2` | 5 | 15900/15900 | 15636/15639 | 3235 (2269) |
| `b4` | 6 | 10000/10000 | 5005/5008 | 260 (243) |
| `b4-end` | 4 | 13500/13500 | 9412/9415 | 3 (0) |

Every case visits the cartridge's scenes in the cartridge's order.

The state's misses are one frame at a load: the cartridge writes the new `$0100` while the load is still running, with `$011F`
at 1 or the last scene's bytes in the rest, and the port shows its load done. Nobody has control there.

## 3. What was wrong, each fixed at its mechanism

| what was seen | the mechanism | written in |
|---|---|---|
| 008 and 17B: another idle pose | a gate op that finds the screen black jumps in its own visit | gate_warp_fd_family.md |
| 057: the people under the letters | a letter's sub pixel is the sprite it covers | field_caption_plane.md sec. 10 |
| `e`, one lit frame too many at DF / E1 / FF 96 | the picture goes out in the vblank the op spins to | oracle_rdnmi_rule.md sec. 2 |
| 0AC's flames a step out of phase (`endings_cmp.py 159`) | a song back below line 211 finds the field's IRQ gone by | song_load_freeze.md sec. 12 |
| 17B: an answer that took one more press | the press on the frame a question ends only arms the cursor | textbox.md |
| 02D: the stage's lights a frame late | `F5` reads the song's marker at line 228 | sequence_table.md sec. 13 |
| 02D: an object on the arrival's tile | without the lead (`$0197` bit 7) nobody takes the arrival's place (C0/42B8 is the lead's own op) | here |

## 4. Time only

- 04F begins 1 frame later on the cartridge: the port refuses to walk that load (`NOT WALKED: CAD9: class 1 with $1780 = 3
  (C0/CF21)`) and its fallback prices 13,458,968 + 195,728 cycles, the cartridge 14,278,924.
- 057, 1 more: the CPU's price is the cartridge's (14,248,171 against 14,248,172); what is short is the wait for the SPC in C7
  (16,368 against 105,974), the class of other_endings_picture.md sec. 5.
- 0FC, 1: `NOT WALKED: palette: C0/7283`, as 18E there.
- `FF 2B` and `FF 2F` open a frame after the op's own in the port (d = -1 through them; 058 keeps it). Every picture of theirs
  is the cartridge's at that shift.

## 5. Not covered

- The way to each ending (endings_inventory.md sec. 6-7), and what a real save's flags change.
- 17B's doors were each taken once; a talk's other answers were not all chosen.

## 6. Checks

`ending-scenes-<case>-vs-rule-cartridge`, six, full tier. Mutations: the gate op a pass late and the question's press spent (`17b`), the letter over
the map (`k`), DF without its blank (`e`), op F0's fade a step slower (`b2`, where no press falls on
the frame a question ends), the marker read early and the arrival given to object 1 (`b4`),
and op F0's fade again (`b4-end`, where the marker falls on the same frame read either way). The song below line 211 is 0AC's, in `other-endings-159-picture-vs-rule-cartridge`; the letters of the
frames between are `field-native-letters-over-people-equal-the-composed-frame`'s.
