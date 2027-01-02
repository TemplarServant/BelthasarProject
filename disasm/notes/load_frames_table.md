# Could a table say how long each load is black? (measured 2027-01-02)

The game prices every stretch it does not run in -- a room's load, a world's, a menu's two halves, a stage's opening -- by
walking the work the cartridge did there (`field_cost.c`, `lz.c`, `menu_cost.c`), and the black frames come out of that. A
table of lengths, one a place, would be far less code. This is the measure of what it would cost.

**Worlds, the world's menus and maps, the menu's opening, the stages: yes.** The table gives the very frames.
**Rooms: no.** The table is near (78.7% exact), but a room one frame longer or shorter is another game further on in 47 of the
124 legs where the table moved one. Rooms keep their walks.

## 1. The method

`CT_LOADLEN_LOG` writes a run's loads, `CT_LOADLEN_PLAY` gives each the length a list says (`src/core/load_lengths.c`; the
format is in docs/DEBUG_SURFACE.md). `tools/load_frames_table.py` logs the whole route and the attract (224 legs, 1,934 loads) and
enters each of the 496 rooms cold (`log`, `rooms`), and then:

- `table` -- each load against the length the OTHER visits of its place give (their median), so no load grades itself;
- `cart` -- the same against the cartridge, from the runs kept of earlier grades (none was made for this);
- `bias <n>` -- every load n frames longer, the pad moved with it inside the black, and the game's anchors compared
  (cost_price_dependence.md sec. 1: clock, cursor, party, story at every load and fight);
- `asif` -- the route with every room as long as the table says;
- `posts <n>` -- the route with a room's first sounds n frames before its black ends, not where its scripts' work puts them.

A played list changes nothing by itself: the same program, its own list, 15 legs, 374,576 frames the same.

## 2. The table against the walks

| what | places | loads | exact | off by 1 | by 2 | by 3 or more |
|---|---|---|---|---|---|---|
| worlds | 8 | 277 | 100% | | | |
| the gauge, there and back, and its trip | 13 | 90 | 100% | | | |
| a world again (after the menu) | 3 | 11 | 100% | | | |
| the menu's opening | 4 | 182 | 100% | | | |
| stages | 10 | 16 | 100% | | | |
| power-on | 1 | 2 | 100% | | | |
| a reset | 1 | 6 | 66.7% | | 33.3% | |
| a room again (after the menu) | 60 | 172 | 95.7% | 4.3% | | |
| rooms, by the route | 322 | 1,178 | 78.7% | 16.5% | 1.6% | 3.1% |
| ...the sprites of each load added as they were | | | 81.2% | 17.7% | 1.1% | 0 |
| rooms, by the route and cold | 496 | 1,674 | 71.3% | 23.7% | 2.5% | 2.5% |
| ...the sprites added | | | 73.5% | 24.7% | 1.9% | 0 |

Loads of a place seen once are not graded (rooms: 130 by the route, 174 with the cold ones). A world's own work varies by 0.003 of a frame between visits; its length moves only
by the Black Omen in its sky (304 thousand cycles) and the sound its exit waited for, both added to the table's number. Whether its first
pass runs at once (`entryEarly`) came out right 277 times of 277. Of the menu's opening only the 16 frames of a cartridge with no save
were met. The worst rooms are those whose sprites depend on the story: 0B4 is 12 frames over, 134 eight short.

## 3. The table against the cartridge

178 legs are known among the kept runs, 814 rooms on both sides (26 more, lit by a script, left out).

| black frames less the cartridge's | 0 | 1 either way | more |
|---|---|---|---|
| the walks | 777 | 22 | 15 (1.8%) |
| the table | 614 | 146 | 54 (6.6%) |
| the table, sprites added | 628 | 153 | 33 (4.1%) |

## 4. What a frame more or less changes

The attract, 43 anchors, always in the same order:

| moved | +1 | -1 | +2 | -2 | +3 | -3 |
|---|---|---|---|---|---|---|
| worlds (5) | none | none | none | none | none | none |
| stages and the title (7) | none | none | none | none | none | none |
| rooms (23) | none | none | party 9 | clock 39, cursor 37, story 4 | party 9 | party 9 |

(The numbers are the anchors at which the thing differs. At -2 and -3 the rooms too short to lose so much are left alone.)

The route with the table's rooms (`asif`): 253 loads moved, on 124 legs. 62 of them play the same frames, 15 differ for a while and
meet every anchor with the same clock, cursor, party and story, **47 are another game**: 40 by an anchor (28 of them by the party or the story),
7 by entering another room (33, 102, 114, 117, 122, 150, 155m). Of the 55 that differ and end, 21 differ first in the sound's page: a song's load came a frame
earlier or later against the music's tick, and the fight's or the script's wait for the sound let go on another frame. That is the
class of docs/DECISIONS.md 2026-11-07 (the release follows the sound processor's tick, and the next seed follows the release).
The other 34 differ first in something that counts frames (a tile animation, a script's place, the pad's repeat); three of them (90, 92, 105) in
the pad itself, where the measure's own shift of the buttons may be to blame.

So the differences are of the kind the port may have against the cartridge -- but a port that had them on 47 legs could no longer be
graded by the route, whose pads were played on the walks' lengths.

The sounds (`posts 8`): 203 legs have a room that sends some. 170 play the same frames, 9 meet every anchor the same, 24 are another game. The
sounds' place inside the black is worth as much as its length.

## 5. What follows

- The walk of a world's load, of its return and of the gauge can become a table of cycles, one a place, with the Omen and the exit's
  sound added. Proof: `CT_LOADLEN_LOG` of both builds the same, and `legs_ab.py` equal.
- The walks of a room's load stay, and the place of its first sounds with them. A table of the rooms would need every leg of the
  route recorded again, and would leave 5-7% of them two frames or more off the cartridge, for 1.8% now.
- A change of any length is proved harmless to the rest by `legs_ab.py --lengths`, which gives B the lengths A had.
