# How many frames a sprite sheet has

2026-12-23. Why the art packs' export wrote chopped-up pictures (`field/000/248.png` to `254.png`), and the rule it follows now
(`src/mods/artpack.c` `framesHas`; check `art-export-frames-vs-rom`, `tools/artpack_frames.py`).

## Why the data file packs too many

`assets/extract_assets.py` (`pack_sprites`) packs a sheet from frame 0 to the highest number it finds: 38,765 frames in 436 sheets. Two
things raise that number.

* **A scene's held frames.** Every operand of op 0xAC in a scene counts for every sheet of that scene. This is most of the excess:
  239 sheets have more frames than their table.
* **`$FF` in an animation**, in 11 sheets, the party's seven among them: those are packed with 255. It ends a sequence. C0/CB3A,
  which reads the step's frame:

```
CBC2: LDA [$D6] / CMP #FF / BNE ->CBDA               ; a frame: SEC, RTS
CBC8: $D6 -= the step / $1681,X := $FF / LDA [$D6]   ; the end: the sequence's first step again
CB9E: LDA [$D6] / CMP #FF / BNE ->CBDA               ; the same in mode 2 ($1780,X = 2)
CBA4: $7F0B01,X counts the repeats down / CLC        ; the end: no frame
```

**The first step is not tested again.** The party's animations 44-48 begin with `$FF`, so C0/CBD8 returns `$FF` itself and C0/CC04
takes it for a new frame: `$0F01,X := $FF`, and the figure is drawn from row 255 of its table. For Magus (254 rows of `$28` from
`$DC:0000`) that is row 1 of Crono's: his own tiles in Crono's layout, a jumbled figure that stays on the screen (`$1A81,X` = 1).
The port does the same. Measured on 2026-12-23, from a poked state (`saves/field_re/magus_anim44_1b0`, a recipe): the same `$0F01`,
`$1B00`, `$1680`, `$1681`, `$1780` and `$1A81` step by step, and the same pixels where he stands, before and after; also with him as
the leader. Check `field-anim-first-step-ff-shows-row-255-vs-cartridge`.

The story does not reach it. Only Magus's function 5 plays animation 44 (`AB 0C / AA 2C`, after his vanishing), in 1B0, 1D8 and 1DD:

* 1B0: its caller (object 10, function 6) gets there with `$7F:00BA` bit 7 clear alone; with it set, object 11 leaves for 1DA first.
  Scene 179 sets the bit, when the Epoch takes off, before Magus can join, and no script clears it;
* 1D8: the Epoch's cockpit without that bit, so before he joins too;
* 1DD: nothing calls it.

An art pack has no picture for a frame 255: the game's own is shown.

## The assembly table's end

`$E4:2300` holds 231 long pointers, one a table, 40 bytes a frame for a figure of 4 units (80, 120 and 240 for 8, 12 and 24). A
table ends where the next one begins, whichever pointer that is: they are not in order. For 429 of the 436 packed sheets the
distance is a whole number of frames. The other seven are the last table of a bank:

| sheet | table | ends |
|---|---|---|
| 3, 504 (Robo) | `$DC:C080` | 199 frames, then zeros to `$DD:0000` |
| 322, 502 | `$DD:FC08` | 8 frames, then zeros to `$DE:0000` |
| 462 | `$E1:E000` | 45 frames, then zeros to `$E2:0000` |
| 431 | `$E3:F140` | 25 rows, then zeros to `$E4:0000` |
| 218 | `$DE:BF40` | 2 rows, then zeros to the string table at `$DE:C000` |

No table has a row of zeros before its end, so the first one is the end. The party: Crono 248, Marle 241, Lucca 244, Robo 199, Frog 245,
Ayla 255, Magus 254. A frame past the end is the next sheet's layout filled with this one's tiles.

## Animations that go past the end

The cartridge has no bound: an object that plays such a step gets the neighbour's layout. So the data file keeps its frames and
the game is unchanged; the export and `--art-check` count these frames as the figure's.

**In the sheet's own set**, ten sheets, 62 frames. Nine share the set of a figure with a longer table; 231 has its set to itself.

| sheet | frames | named past them |
|---|---|---|
| 10 | 15 | 15-18 |
| 120, 202, 238 | 4 | 4 |
| 171 | 13 | 13-25 |
| 195 | 2 | 2-17 |
| 214 | 3 | 3-17 |
| 231 | 2 | 2-8 |
| 282, 283 | 8 | 10, 11 |

**The walk and the run where the set has none.** The move ops call C0/5614, which stores 1 or 6 in `$1680,X` by the speed alone; the
lookup then reads the bytes of the next facing or of the next set. That adds 54 frames in 39 sheets.
Scene 083, object 36, loads sheet 107 (a set of one animation, 2 frames) and moves right
(`92 E0 20`): its steps are 0, 1, 2.

**Looked for in the port** (2026-12-23: `$0F01,X` of every object on the screen against the end of its `$1300/$1380,X` table, the first
3,000 frames of scene 083 and of each of the 46 scenes that load one of the ten sheets, nobody at the pad):

* scene 083: frame 2 of the 2-frame table `$DE:70D0` (sheet 107's), as the script says;
* the ten sheets: not found. Sheets 10, 120's table, 171 and 195 were drawn, always inside their tables; 214, 231 and 282's table never
  came on the screen. A scene that needs the player or the story further on was not reached, so this does not say they never show.

(While a fight or a stage runs, the page of `$0F01` holds other data: readings there are no frames.)

The scripts' op 0xAC (a held frame) names no frame past the end of the sheet its object has loaded. Read by object, over
every script: the operands that looked too high for one sheet belong to objects that load two (scenes 01F, 049, 055, 08D, 1A3-1A5, 1A7).

## The rule

A sheet's frames are the rows of its assembly table up to the next table or the first row of zeros, plus those its own animations name
past that, up to `$FF`, with 1 and 6 read in every sheet. All of it is in the data file already (`CT_ASSET_TABLE`: the sprite
records, the pointers, the animation sets), so the players' data does not change. 9,324 of the 38,765 packed frames remain, 116 of them past a table's end.
The data file has fewer frames than the table for 39 sheets, by up to 8: poses that nothing names. The export does not write those.
