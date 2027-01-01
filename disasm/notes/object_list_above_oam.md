# The object list above the OAM placement: a survey (P3)

2026-12-23. A reading and measuring pass; its proposal was taken the same day (docs/DECISIONS.md) and step 1 is in (sec. 6). It
answers five questions for the cut docs/DECOUPLING_PLAN.md leaves open in P3 ("the cut above the OAM placement (the object
list)"): where the lists are built, who reads the OAM back, what the ROM decides while it places, what a list would hold, and what is not worth changing.
File:line are those of main at 73016708.

**In short.** The field's OAM is a copy: given the draw list, the objects' records and the refusals, it comes out byte for
byte. So a list can be recorded beside the placement, checked against the mirror, and handed to the readers that today ask an
entry "whose are you?". The drawers themselves should go on reading the OAM: they are the reference picture. Four small steps,
sec. 4; the third (the fight) is the one that removes a guess.

## 1. Where the lists are built, and where an object becomes entries

### The field

| Step | ROM | Port |
|---|---|---|
| An object enters the draw list: a bucket of four lines of its screen Y (`$0A80 >> 1 & FE`), linked at the head | C0/A9CD-AA06 (`$0E00,Y` heads, `$0E81,X` next) | `CtObjListLink`, src/core/room/move.c:5890 |
| Only objects in the window are linked: camera -4 / +4 half-tiles across, -2 / +5 down | C0/A88D-A8E3; out: C0/A910-A921 -> A98A | ct_vm.c, the frame legs |
| The frame's tiles and offsets are staged (class 0 / 1 / 2: 1 / 2 / 3 visits) | C0/CAD9 | `CtAnimDrainVisit`, src/core/room/move.c:5148 |
| **The walk**: buckets `$7E` down to 0, each chain from its head | C0/B2A5-B2C2 | `CtAnimDrawPass`, src/core/room/move.c:5386 |
| The gate and the placement: refuse, or write each piece's X, Y and high bits to its record (`$7F:4BC0 + $1700,X`) | C0/B309 -> C0/B701 -> B788 / B8CA (class 0), C0/C73A (class 3) | `CtAnimRelease` 5304, `ctOamEmit` 5196, `ctOamEmitClass3` 5266 |
| **The object becomes entries**: its records are copied to its group's cursor | C0/B30F-B3DE (class 0), B3DF, B4B8, B5AF | `ctOamStage2Copy`, src/core/room/move.c:5368 |
| The entries the last frame used and this one did not are hidden (Y = E0) | C0/B2C4-B306 | end of `CtAnimDrawPass` |
| Shipped, `$0220` bytes | C0/ECA3 (the NMI) | the picture reads the mirror: `fieldFrameObjsFill`, src/app/field_sprite.c:284 |

`CtBuildFieldOAM` (src/render/oam.c) is not this path: it is a model the harness runs. It does not know the refusals
(disasm/notes/oam.md).

### The fight

| Step | ROM | Port |
|---|---|---|
| The park: Y = F0 on entries 4-127, high table AA | CE/F066 | `CtBattleOamBuild`, src/render/battle_oam.c:253 |
| **The list**: present combatants by foot Y, descending; one flagged "front" (`$A5CD`) gets a second entry with key FE | CF/E83F-E8A1 | the same function |
| **The combatant becomes entries**, at the cursor `$1DC9` from entry 4: [number row, icon or front effect objects] -> cells -> [rear effect objects] -> shadow -> afterimages | CF/E8B4-E923 | `entryHead`, `cellsLay` 123, `fxObject` 143, `numberRow` 198, `groundShadow` 213, `afterimage` 232 |
| A program's cloud pushes everything 16 entries back | CD/2BFC | src/core/battle/battle_nmi.c, `battleOamBuildCheck` |
| Entries 0-3, the hand and the bracket | bank C1, the main loop | the host's latches (`handOamShown`, `brkOamShown`) |
| Shipped | CF/E300 | `CtBattleOamShipped`, src/core/battle/battle.c:5549 |

The fight has a second list in the port. The painter (`battleCombatantsRender`, src/render/fight_figures.c) walks the same order and
records `CtFramePieces`; each piece then looks for its OAM entry (sec. 2).

### Elsewhere

The overworld's placement is C2/0CEA (a linked list from `$B500`) -> C2/0D08; the port keeps the figures it drew and the pieces
before the cut (`CtWorldOamFigs`, `CtWorldOamWide`, src/core/world/world.c). **The overworld already has the list this survey is
about.** The `$C3` stages and the title write their own OAM shadow from the overlay's code.

## 2. Who reads the OAM back

"Asks for" is the information wanted; **identity** means a thing the ROM knew before placing and the OAM does not carry.

| Reader | Where | Asks for |
|---|---|---|
| The field's sprite part | src/app/field_sprite.c:284 `fieldFrameObjsFill` | the 128 entries, tiles, palettes; **identity** by a side table: `CtFieldOamTag` (src/core/room/move.c:5341) gives entry -> object, frame, unit |
| The field's drawer | src/app/field_sprite.c:398 `fieldOamDraw` | place, tile, flips, palette, priority, the line limits; the owner, for the frames between and the iris's clip |
| A fight's boot pictures | src/app/field_bcompose.c:343 | the same, on the last OAM the field shipped; no owner |
| Frames between, the field | src/app/field_sprite.c:457-459 -> src/mods/motion.c:26 | **identity**: the object and its place in the map; an entry with no tag moves by its own slot |
| Frames between, the draw order | src/app/field_nmi.c:282 `fieldSpriteOwners` | not the OAM: `fm->figs.order`, the port's own walk of the draw list |
| The widescreen's sides | src/app/field_flow.c:359 | not the OAM: `fm->figs.order`, "does the ROM draw this one?" |
| Pieces past X 255 in the wide picture | src/app/field_sprite.c:432 | X bit 8, read as +512 instead of -256 |
| The extra lines | src/app/field_tall.c:263 | not the OAM: the objects and their sheets |
| Art packs | src/app/field_hd.c:31 `fieldHdDecide`, src/mods/hdraster.c | **identity**: it regroups the entries by owner (a loop of 128 inside 128), then proves each one shows the unit it names |
| `CT_IDCHECK` | src/app/field_sprite.c:366 | **identity**, the same regrouping |
| The fight's sprite part | src/app/field_bpieces_oam.c:133 `frameObjsFill` | the entries, tiles, palettes |
| The fight's pieces | src/app/field_bpieces_oam.c:162 `CtBattlePiecesFromOam` | **identity, guessed back**: a piece takes the first free entry of its class at the same place, size and flips (line 187) |
| The fight's drawer | src/render/battle_pieces.c:51 | tiles, colours, palette, priority of the entry; the order and the owner from the piece |
| The overworld | src/app/host_world.c:618, src/render/world_pic.c:54 and :100 | the entries; **identity** and uncut pieces from the lists the build kept |
| The `$C3` stages | src/render/seq_pic.c:178-211 | the entries, as the PPU; the frames between match entry i with entry i of the frame before (src/render/seq_pic.c:613) |
| The title | src/render/title_pic.c:122, src/mods/title_intro_mods.c:18 | the entries, as the PPU |
| The menus | none | their hands and icons are widgets (`src/render/menu_pic.c`), no OAM is read |

The harness reads it too (`--checkoam`, `--vmdiff`, the sweeps): it compares bytes and stays as it is.

So four readers want identity and get it from a side table, one gets it by matching places, and two walk the draw list a second
time on their own (`fm->figs.order`).

## 3. What the ROM decides while it places

Each must come out the same. "Seen" is on the cartridge under the rule: 67 states of the recipes, taken 61 frames in; 230 states
for 240 frames each (104 of them the playthrough's, legs 00 to 103) for the line limits and the rotation, 20 frames for the
runs; and the attract demo, 9,800 frames. The programs were throwaway (a counting oracle build and a script over `--peek`'s
WRAM); the port's own counts are over 504 scenes, 150 frames each.

1. **The mirror is a copy.** Walking `$0E00 / $0E81`, taking the group from `$0F80 & 0C`, the count from `$1201 & 3` and the
   bytes from the records gives the cartridge's `$0700-$091F`, byte for byte, on 65 of the 67 states (320 objects). One of the
   other two is item 8; the last is the gate warp, a stage that writes the mirror itself.
2. **Three runs, no bound.** Group by `$0F80 & 0C` (C0/B334-B33F): C at entries 4-27, main at 28-103, B at 104-127, from
   constant cursors (C0/B28F-B2A3). The emit loop never tests a limit; only the hiding does (C0/B2D3 `CPX #08A0`, B2E9
   `#0900`, B2FF `#0770`). An overflow would write on into the next run, or into the high table. *Seen,* by the cursors: main 56 of 76
   (attract, loc 01B), B 24 of 24 (the same), C 24 of 24 (loc 1DC): two runs filled to the last entry, none passed. The port's
   scenes: main 60 (scene 167), B 24 (scene 263), C 8, none passed. (The marks `$017B / 7D / 7F` are no measure: every load
   starts them at the limits, C0/0BAB-0BB8, so that the first pass hides all.)
3. **Who disappears when room runs out: nobody, at the placement.** There is no eviction to preserve. What drops sprites is
   the PPU, by line: 32 sprites, then 34 slivers, the lowest index kept in range and the highest losing its slivers. *Seen:*
   over 34 slivers on the Dragon Tank's fight (11 frames of 240, 51 entries on screen), on loc 087 in the attract (f7473,
   f7476) and in the Telepod demo (51 frames); over 32 sprites only on the gate warp.
4. **The order.** The bucket (four lines), then the chain: linked at the head, so the last relinked is in front; the party
   relinks last (C0/A846-A867). *Seen:* `m81_nuns_lake`, bucket `$78`: objects 1, 3, 18, 16, 11 in that order, 18 and 16 in
   group B at entries 104 and 108. The fight's is the foot Y with a selection sort whose ties keep the lower object.
5. **No rotation of priority, in the field, the fights and the overworld.** Their NMIs write `$2102 = $2103 = 0` (C0/ECA5-ECA8;
   C2/0187, 16-bit; CF/E300). **The `$C3` stages do turn it on**: the hook at `$7E:380B` leaves `$2103` = 80 and the address at
   10, so the PPU starts at entry 8, the same entry every frame. *Seen:* on the title and on every stage met, from that hook's first
   frame, and on no line of the field or of a fight. The port has it (src/render/seq_pic.c:114). A search of the ROM does not
   find it: the store is in the compressed overlay.
6. **The cut in Y** depends on the object's screen Y (C0/B7D9-B8C7): three paths, and a piece that would wrap back onto the
   picture gets Y = E0 (`ctOamClamp`, move.c:5171; class 2 keeps everything on the middle path). *Seen:* 57 pieces at E0 in the
   67 states.
7. **The cut in X** is none: X is 9 bits, bit 8 to the high table (`ORA #AA`). *Seen:* 20 pieces with bit 8 set. The fight is
   different (CF/EB60-EB7C): bit 8 is set when the Y left the screen, too, which is how it hides a cell. Its park is Y = F0.
8. **The refusal, and one neighbour's byte.** An object whose frame is not all staged emits nothing (C0/B701 SEC -> B30E). The
   next one takes the place it would have had. In the port: 14 of 504 scenes refuse at least once, scene 167 35 times. And
   class 0 on the "Y >= 100" path writes a fifth record (B7DD's loop, 5 / 4 / 4), whose Y belongs to the next object's first
   piece. *Seen:* `S5_mvfix`, object 25 at screen Y 271 leaves E0 in object 20's record, which had already been copied as 7F.
   So the list has to be taken at the copy, not read from the records at the end of the pass.
9. **What is shown is a frame older than the state.** The NMI ships the last mirror, after sending the tiles the drain queued
   (C0/B1B2). A record holds the frame its last completed drain staged, not `$0F01,X`: the port keeps that beside the pass
   (`ctRecordFrame`).
10. **The shadow takes four entries for one** (CF/EAB6-EABD), and the cloud moves the rest 16 back (CD/2BFC). Both change who
    is inside the 32 a line.

## 4. The proposal

**One record an object, written where the object becomes entries** (`src/core/room/draw_list.h`, in since step 1). Kept outside the
WRAM, as the tags are. (This survey first said it had to be carried in `CtVmMoveStatics`, for the look-ahead's pass on a
copy of the WRAM. It does not: that pass ends before the draw, src/core/room/ct_vm.c:1981.)

```c
typedef struct CtFieldDraw {
  int16_t obj;            // the field object (0-63)
  uint8_t frame;          // its sheet's frame the records hold
  uint8_t first, count;   // its OAM entries; 0 = refused
} CtFieldDraw;
```

It holds what a step needs and no more. Step 3 adds the fight's own (the combatant and the kind of piece); art larger than a
16x16 unit will want the object's screen place before the cut, its palette and its priorities.

It is a recording: the walk, the gate and the copy do not read it. It adds to the OAM what the OAM cannot say. It does not
replace `CtFrameObjs`; an entry's `owner`, `sheet`, `frame` and `unit` become a lookup in it.

| Step | What moves | Proof, with the checks that exist |
|---|---|---|
| 1. Record the field's list; a debug check rebuilds the mirror from it. **In** (2026-12-23), sec. 6 | nothing reads it | the new checks `field-draw-list-*` (sec. 3 item 1's comparison, on the port's own pass, every frame); `sweepdraw-b271-gate`, `sweepstage2-oam-copy`, `field-oam-party-walk-game-vs-cartridge`, `vmdiff-oam-lockstep` unchanged |
| 2. **In** (2026-12-23), sec. 9. The field's identity from the list: the tag table goes; `fieldHdDecide` and `CT_IDCHECK` take a figure as one record and its entries as a range | who an entry belongs to | `field-sprite-ids-*` (4), `field-hd-art-*` (3), `art-pack-lands-pixel-by-pixel`, `art-pack-own-colours-*`, `field-motion-owners-explain-the-attract-motion`, `field-native-frames-between-*`; `tools/port_ab.py` over the attract, 0 differ |
| 3. The fight's builder records its list; the pieces take their entries by (combatant, kind, position in the run) instead of by place. **In** (2026-12-23), sec. 8 | the matching at field_bpieces_oam.c:187 | `battle-pieces-vs-built-oam-through-vram-and-cgram`, `battle-pieces-marle-heal-*`, `battle-pieces-roly-dissolve-*`, `battle-oam-builder-on-the-cartridges-wram-vs-oracle`, `battle-motion-owners-explain-the-fight`; `CT_BATTLE_PIECES_SRCTRACE=1`: the same pieces switched, none kept that was not |
| 4. **In** (2026-12-23), sec. 10. "Does the ROM draw this one?" from the list, for the widescreen's sides | `romList` in `fieldWideLatchFrame` | `wide-side-object-keeps-its-halves-priorities`, `wide-side-scenes-*` (4), `wide-side-colours` |

Each is one PR and leaves the picture as it is. Step 1 can go first and alone; 2 and 3 do not depend on each other. Step 4 is
last because `fm->figs.order` also decides the lead's animation and the occluders: only the question above moves, not the array.
Measured in step 4 (sec. 10): the list and `fm->figs.order` do not name the same objects on every frame, but the refusals are not where
they part. This survey expected them to be, and they are not: the draw gate (field_frames.c, "THE DRAW GATE") already leaves out of
`fm->figs.order` whoever has `$1B00,X` bit 7 clear, and a refused object is one of those. Only the lead is not gated; no run met him refused.

What it opens, and nothing does today: a figure drawn from art larger than its 16x16 units (P6) needs the object's own place and
its whole frame, `sx / sy`, `sheet`, `frame`. The entries give them only when every piece is on screen.

**Risk.** Low for 1, 2 and 4. In 3 the painter's order must agree with the builder's, class by class; today a place that is
wrong falls back to the painter's pixels without a word, and after the step it would draw the wrong entry. So step 3 should first
print, beside today's match, the entry the list names, and switch only when no picture of the attract and the recipes' fights
differs.

## 5. What is not worth changing

- **The drawers stay on the OAM** (`fieldOamDraw`, `battle_pieces.c`, `worldObjLine`). The line limits, the order between
  groups, the cut pieces and the fifth record live there. Drawing from the list would mean placing again.
- **The placement itself.** `CtAnimDrawPass` and `CtBattleOamBuild` are byte-exact ports with sweeps on them.
- **The `$C3` stages and the title.** Their sprites come from the overlay's tables: no object to name, and each already draws from
  a part of its own. The match by index in the frames between works because an entry keeps its slot there.
- **The overworld.** It has its list; at most it takes the struct's name one day.
- **The menus.** They read no OAM.
- **A single list for the field and the fight.** One struct, two recorders. Their orders, cuts and hiding differ (items 2, 4, 7),
  and a common walk would have to branch on all of them.
- **More than 128 entries, or no line limits.** That changes the picture: a mod, for P5 or later.

## 6. Step 1: the field's list (2026-12-23)

`src/core/room/draw_list.c`, called from four places of `CtAnimDrawPass`'s walk (src/core/room/move.c): its start, each object's copy, each refusal,
its end. `CtFieldDraws()` gives the last pass's list. Nothing reads it yet but the check.

`CT_DRAWLISTCHECK=1` takes the mirror before the pass and each object's pieces at its copy, lays them where the list says, hides
what the pass before used and this one did not, and compares all `$0220` bytes with the mirror the pass left; it also compares
each entry's object, frame and piece with the tag table. One line at the end of the run:

| run | passes | objects | refused | entries | changed after their copy | mirror differs | owner differs |
|---|---|---|---|---|---|---|---|
| scene 167, 300 frames | 301 | 4,478 | 78 | 18,804 | 335 | 0 | 0 |
| the attract demo | 5,707 | 28,320 | 93 | 131,664 | 230 | 0 | 0 |

"Changed after their copy" is sec. 3 item 8 at work. Reading the records at the end of the pass instead gives the wrong mirror,
and so does giving a refused object entries: the check's two planted faults.

Pictures: `tools/port_ab.py` main (f87a9db4) against it over the attract, 4,546 pictures, 0 differ. Cost: none measurable (scene
167, 1,500 frames, the best of five runs: 7.60 s against 7.59 s). Checks: `field-draw-list-rebuilds-the-oam-mirror` (quick),
`field-draw-list-rebuilds-the-oam-mirror-over-the-attract`.

## 7. Step 3, on paper: the fight's list against the matching by place (2026-12-23)

No game code. A throwaway build (branch `claude/o5-step3-measure-wip`, not to be merged) answered, for every piece of a fight's
picture, whether the entry a list would name is the one the matching by place takes. The list's answer: the n-th entry, from
127 down, that this build laid for the piece's kind and combatant, where the piece is the n-th of them the painter records.

| run | pictures | with a difference |
|---|---|---|
| the attract demo | 1,025 | 0 |
| `forest_wait_ambush_active`, `m81_nuns_lake`, `l1df_lost`, A pressed | 4,553 | 0 |
| the playthrough's legs 00-39 and 41, their first 14,000 frames (12 of them with a fight) | 71,878 | 37 |

PC cells, enemy cells, dissolving corpses, numbers, shadows, the cloud, the bracket and the hand: the same entry every time. All
the differences are effect objects, 75 pieces of 22,367 on the route (legs 26 and 35). In the cases printed, the builder had laid
a cell off the picture (x -134, y 236; x -247) that the painter does not record, so the count slips by one.

**What step 3 has to do, then.**

- **A list made new by each build.** The builder's tags are not cleared: an entry the last build used and this one did not stays
  tagged, parked at Y F0. Counting by them gave a wrong entry on 171 of the attract's 1,025 pictures. (The matching by place
  never lands on them, so nothing shows today.)
- **An effect piece carries its cell's number**, or the painter records the cells it skips: a count alone is not enough there.
- The list outlives a build on the frames without one (`$A028` held), as the image does, and moves 16 on with a cloud.

**The art pack's fields** (branch `claude/pack-fights-179801599023866`, unfinished when read: `CtFramePiece.sheet`, `frame`, `unit`).

| Field | From the list? |
|---|---|
| `sheet` | yes: it follows from the combatant (a member's id, or `$100` + the enemy's) |
| `unit` | yes: a cell's place in its run |
| `frame` | **no**: it is the pose whose tiles the OBJ image holds. The builder lays places and names; the tiles come with an upload, which can be a picture older or newer (`g_bObjPoseUp` in that branch). It stays with the upload |

The figure itself (`first`, `count`) also comes from the list; that branch finds it by looking for runs of one sheet and frame
with the units counting down.

The afterimage and the status icon, which no fight above drew, are in sec. 8's runs.

## 8. Step 3: the fight's list (2026-12-23)

`src/core/battle/fight_list.c`. `CtBattleOamBuild` begins the list where it parks the mirror and records a run at each of its copy loops:
the combatant, the kind (the tag's), which of its runs of that kind, the first entry and the count. The run number is an effect
object's row of the matrix `$A3DF` (a combatant can hold several) or an afterimage's copy (four, the newest first). battle.c, which keeps
the image, moves the list with it: 16 on under a cloud, and shipped when the NMI ships.

The painter says what each piece is in the same words (`CtBattlePieceKeys`, an array beside the pieces, like their classes: neither
`CtFramePiece` nor the compose changed). The place in the run is the ROM loop's own number: the cell of an effect's frame, the
unit of a PC's or an enemy's layout, the digit's column of the row of four (the builder does not lay the leading blanks; MISS is columns
2 and 3).

`CT_FIGHTLISTCHECK=1` compares, piece by piece, the entry the list names with the one found by place; it also reads the list
against the builder's tags and looks for a shown entry no run covers.

| run (tools/fight_list_check.py) | pictures | pieces | another entry | what it brings |
|---|---|---|---|---|
| the attract demo's three fights | 1,570 | 53,180 | 0 | 464 pieces of afterimage, 4,096 of the cloud |
| the Dragon Tank (scene 01C), its whole fight | 5,386 | 221,934 | 0 | effect cells off the picture |
| the nuns, every hit putting to sleep | 2,562 | 64,552 | 0 | 1,571 status icons |
| `l1df_lost`, A pressed | 2,456 | 82,843 | 0 | 288 pieces of afterimage, bracket and hand |
| `forest_wait_ambush_active`, A pressed | 1,370 | 19,130 | 0 | a corpse's dissolve |
| `m81_nuns_lake`, A pressed | 3,562 | 82,486 | 0 | |

No piece was missing from the list, no run held an entry another had laid, and no shown entry was outside it.

An effect cell counted among the painted ones, without its number, names the wrong entry for 24 pieces on 12 pictures of the
Dragon Tank's fight and for none in the attract: sec. 7's legs 26 and 35, met here from a recipe.

### 8.1 The switch

`CtBattlePiecesFromOam` takes a piece's entry from the list. The search by place is left in `CT_FIGHTLISTCHECK` alone. A piece the list
does not name keeps the painter's pixels, as one with no entry at its place did: none on any run above. `frame` is still the
tile upload's (sec. 7): the painter sets it as before.

Against the build before the list: `tools/port_ab.py` over the attract, 4,546 pictures, 0 differ; with `--mods`, 601
pictures, 0 differ; the `CT_BATTLE_PIECES_SRCTRACE=1` lines (which pieces are switched, which kept) are the same byte for byte on
the attract, the Dragon Tank, `forest_wait_ambush_active`, `m81_nuns_lake` with and without the forced sleep, and `l1df_lost`.

**The status icon's tiles.** It stays the painter's (battle_oam_build.md sec. 8: not measured, for want of a fight that draws one).
The nuns' fight with every hit putting to sleep draws them: with `CT_BATTLE_PIECES_OAMALL=1`, 409 icons on 1,562 pictures, 0 with a
pixel, a colour, a palette or a priority unlike the painter's. So its names are in the image. Switched in sec. 8.2.

### 8.2 The status icon from the image

The icon was the last kind of a fight's sprite whose tiles and colours were not its OAM entry's (src/app/field_bpieces_oam.c
painterOnly; the port's own fallback hurt flash, which no OAM attribute carries, stays). It is now.

**When its tiles are shipped.** The names of CC/F6D4's records are 1A0-1CF, 16x16: tiles 1A0-1DF, VRAM words $1A00-$1DFF.
CC/EE8C-EECB, in the boot's `JSL CC/ED87`, copies `$D1:3900` x $800 to $7E:3100-$38FF; the boot NMI's step 3 (CC/E1B0) ships
`$7E:2D00` x $0C00 to word $1800, so $7E:3100 lands on $1A00. That is every fight's boot, before its first main-loop
iteration, and an icon is armed only by that loop (C1/308C). No later upload of a fight reaches those words: CD/3ED2's callers
ship to CE:F17C ($0080-$0A80, a corpse, $1000 bytes at most), CD/0460 and CE:EFF2 ($5000 up), CD:1308 ($0C00-$1600, $200
words each: up to $17FF), CD/0FFD ($7C00) and, through CD/3ECE, D1/ED49 ($2000) and D1/EDC5 ($6800); the pose uploads of
bank CF go to CC:F967's words ($0080-$0D00), its others to the strip's.

MEASURED on the rule's cartridge (`--peek`, the VRAM after the run) against the 64 tiles of `$D1:3900`: 62 unlike before the
boot, 0 unlike after it -- the forest's Hetakes at f240, f300 and f840, GATO's fight at f900.

**Who can have one.** C1/2F97 is the one routine that turns a status into an icon state (`$A441`), and its two callers
(C1/2E28, C1/3067) run for the three seats. An enemy has none: GATO's status bytes written the same way leave `$A441 + 6` at FF.

**Measured** (tools/status_icon_cmp.py: GATO's fight, the status bytes of Crono and Marle written on both sides on the same
frame, a new one every 40 frames, so each changes into the next): the seven statuses that have an icon, all 14 of its names.
462 icons from the OAM, 0 with a pixel, a colour, a palette or a priority unlike the painter's; 210 of 210 pictures of
f590-f799 the cartridge's. Pinned: fight-status-icons-from-the-oam-vs-rule-cartridge.

**Found on the way, ported on 2026-12-23.** Icon state 3 (berserk) also repaints two colours of the seat's palette row,
C1/3107-313D: battle_status_render.md, "The red of a berserk character", with the cause of the 554 px that Marle's row alone gave.

## Not measured

- The list on the route's legs after 41, and on GATO's six cases of tools/battle_pieces_cmp.py.

- An overflow of a run on the cartridge: none was met, so what it draws is read from the listing only.
- The fight's cursor past entry 127 (`$902D / $8E2D` past `$200`): the most seen on screen was 51 entries, the highest index 55.
- The route past leg 103, whose states this clone does not have, and the middle of the legs before it (only their first frames
  were counted).

## 9. Step 2: the ids come from the list

The tag table (`CtFieldOamTag`) is gone. `CtFieldDraw` also says whose sheet the records show (`by`) and the first entry's unit;
`fieldFrameObjsFill` gives each entry its ids from there and lists the figures (`CtFrameObjs.fig`: object, sheet, a run of
entries), which `fieldHdDecide` and `CT_IDCHECK` walk. A fight and the overworld have none.

Three faults of the ids went with it (review_406_407_409_410.md, 407-1, 407-2, 407-4 to 407-6). None reaches the vanilla picture.

- **The writer is known by the record, not by the object.** Every 8-byte record at $7F:4802 / 4BC2 carries the object that
  wrote it last, its frame and the piece (obj_anim.c `g_ctRecord`); the copy C0/B309 takes one writer's whole run of pieces, or says
  that nobody knows. Scene 0x145: a 12-piece sprite's records run over the next two sets. `CT_IDCHECK`, `--play 'w:20;u:120;w:100'`:
  every enemy figure agrees; the review had 559 of 1168.
- **A snapshot's load (F9) and a WRAM seed** clear the list and work the records out again from the image
  (`CtObjRecordsFromImage`): the frame each object committed, but one between its commit and its last staging visit (`$1B00,X`),
  whose records are said to be nobody's until its template comes. Scene 0x82, F5 at f60 and F9 at f120: the review had 120 of
  261 party figures; all agree.
- **A chip's bit 15 flips nothing** (`ctSheetUnitPixels`, and the composer of src/render/scene.c that draws the figures past the view).
  The drain tests `BIT #4000` alone (C0/CC5F and 14 other places). Frog's walk shows such frames (sheet 4,
  frames 29, 30, 33): scene 0x84 with him in front (`CT_CARRYPARTY=4,128,128`), `--play 'w:20;d:120'`: 161 of 161 figures agree,
  149 with the flip. The review's case (playthrough leg 26 from f4692) proves nothing here: the same with the flip and without.

What a loaded image does not say: which of two objects in one slot wrote the records last. The one with the higher number is taken,
until the next template. Scene 0xE2, F5 at f73 and F9 at f200 (`tools/field_ids_f9.py 226 w:700 73 200`): 1,853 of 2,021 enemy
figures agree (1,769 with the tag table); f30 / f61: 1,585 of 1,593 (1,589). An art pack is not misled: it compares the pixels
first (`hdIsUnit`) and leaves the ROM's figure.

Measured: the attract to f9000, 24,750 figures (6,880 of them in fights), all agree; the 512 locations' first 120 frames, all agree.

## 10. Step 4: what the ROM draws, for the widescreen's sides (2026-12-23)

The sides (a mod) draw the objects the ROM does not. They keep one they drew on the frame before while the ROM does not draw it
yet, and they never draw one beside the ROM's own. That question was answered from `fm->figs.order`, the port's paint order; it is
now `CtFieldDrawn(obj)`: the last pass copied the object's records. `fm->figs.order` still decides the lead's animation and the
occluders. No vanilla run asks.

**Where the two answers part.** The attract (8,353 field frames, 794 with a difference) and the 512 locations' first 301
frames (150,797, 15,749 with one: 63 of the 512, which play in 66 locations):

| | object-frames | where | who is right |
|---|---|---|---|
| refused by C0/B701 | 0 | 55 refusals in the attract, none in the 512 | the same answer, see below |
| an occluder (priority 0 or 1: `fm->figs.occluder`) in the list | 19,877, and 4 in the attract (0AD) | 41 locations | left out, as before: see below |
| the lead with `$0197` = 80 | 2,357 | 059 105 15A 15C 15E 1B4 1C8 1CB 1D3 1DC 1ED 1EE | the list |
| the lead, the list empty | 1,967, and 370 in the attract | 01C 030 04C 04D 04E 07F 0BA 0CC 0CD 0EF 1D3 1DA 1DD 1F6 | the list |
| a list of the room before | 962, all in the attract | the black screens before 112 and 1B1 | neither: it had to go |

- **The refusals.** C0/B701 refuses (SEC) an object of class 0, 1 or 2 whose staging is not complete and whose `$1B00,X` has bit 7
  clear: the latch C0/A88D zeroes the counter (A8FD), and the arm that draws sets the bit (B729, B74E, B775). The port's paint order
  already leaves out every such object but the lead (field_frames.c, "THE DRAW GATE"; class 3 passes ahead of it and is never refused,
  B785). So the expected difference (sec. 4) does not exist for them. A refused lead would be one: the paint order does not gate
  him, the list says no. None was met.
- **The lead is an ordinary object of the walk.** C0/B2A5-B2C2 follows `$0E00,Y` and `$0E81,X` and calls C0/B309 for each; it
  never reads `$0197`. The objects are linked by class: C0/A870-A881, the party's arm, is `AAFD / A88D / C98A / A98A / AB45 /
  A9CD` for any `$1100,X` below 3. Between C0/A7E9 and C0/B310 `$0197` is read at A858 alone, and a negative one only skips the party tail's
  second relink, which moves the lead to the head of its band. So with `$0197` = 80 a party member in the window is linked, walked and drawn, and `fm->figs.order`,
  which has no lead then (`CtScenePlayerLoaded`), was wrong.
- **An empty list draws nobody.** With every head at 80, C0/B2AB branches past C0/B309 for all 64 buckets: a lead outside the
  window was unlinked by C0/A921 (`JSR C0/A98A`). `fieldFrameLegsFrame` drops who is not in the list only when the paint order
  has two or more, so a lead alone stayed.

**The occluders stay out, as before.** The ROM does draw them, so the list has them; the sides treat them as not the ROM's. What
following the list there would do is change the mod's behaviour, with no case that asks for it: with the list alone as the answer the
attract's 5,746 pictures in 16:9 and 37,926 of 126 of the 512 (the 63 with a difference among them) did not change. A possibility, not
taken. The locations where it could show: 002 008 012 024 02C 046 050 053 055 061 062 071 076 081 083 0A1 0C8 0C9 0CB 0E3
0EB 0F6 107 108 10D 121 133 137 13F 149 14F 15F 165 191 196 197 198 19B 19C 19E 1BF.

**A list may not outlive its page.** The list is the port's, outside the WRAM, so whatever wipes the page `$0E00-$0EFF` has to empty
it too. C0/56B0 (a room's load), C0/286C (the menu's reload, through the same `CtObjSceneInit`) and a snapshot's load did. Two more wipe it, and the last room's objects went on answering:

- `$7E:3063`, the opening of every `JML $C3:0000`: a DMA clears `$0900-$1DFF` (with bit 7 of `$0384`, `$0920-$1DFF`). 546 frames
  of the attract's 12,165 (`--selftest`, 14,000 frames), the 962 object-frames above.
- C0/000E, the cold reset: `$0700-$EFFF`. One frame.

The frame's sprite part (`fieldFrameObjsFill`) reads the same list, so under a sequence it carried the old room's figures, all
hidden; it now has none (`field-sprite-ids-name-the-live-tiles`: 364 hidden figures over 91 frames before, 0 now).

Both now call `CtDrawListClear`. **Until the first pass after that the answer is: the ROM draws nobody**, for every object. It
cannot make the sides keep someone of the room before: a load clears `sideShown`, and under a sequence the objects' own cells are
zero (`$1A81,X` = 0: not shown). From the commit C0/0C9A to the load, a frame or two at black, `$0100` already names the new room
while the page, the objects and the OAM are still the old one's, in the ROM too; the list answers for those objects, and the
load empties it.

`CT_DRAWLISTASK=1` walks the page as C0/B2A5-B2C2 does, once a field frame, and compares it with the list, object by object: 0 of the
attract's 12,165 frames, 0 on the
first 101 frames of the 512 locations (50,930 frames, 141,081 objects), 0 on the playthrough's legs 01-29 (their first
3,500 frames: rooms, fights and the way back, menus, the overworld), 0 on five soft resets (the field, the overworld, a fight,
a menu, a shop). Checks `field-draw-list-answers-for-no-room-but-its-own` and `field-draw-list-is-empty-after-a-cold-reset`, three planted
faults: each of the three new calls taken out.

**The pictures did not change.** The step-2 build against this one, every picture compared byte for byte:

| what ran | picture | pictures | differ |
|---|---|---|---|
| the attract, no mods (`tools/port_ab.py`) | 256 | 4,546 | 0 |
| the attract | 16:9 | 11,492 | 0 |
| the 512 locations, 101 frames each | 16:9 | 51,803 | 0 |
| the 57 scenes where the old and the new answer had been counted apart, 301 each | 16:9 | 17,157 | 0 |
| the playthrough's legs 01-29, up to 3,500 frames each | 16:9 | every frame shot | 0 |

So the cases counted above are real answers that no picture of these runs shows.

**Not measured here.** `wide-side-scenes-*`, `wide-side-colours` and `wide-side-light` need the playthrough's later states: of the first only `bird`
ran in this clone, of the others nothing. `bridge`, `ledge`, `arrest`, `cave`, `bones` and `visit` are the ones
where a scene of the mod asks the question, so where the change can show.
