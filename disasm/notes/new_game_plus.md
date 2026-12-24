# New Game +: the button, the question, and what the finished game hands on

2026-12-23. The gap closed by reading here: the boot's Load screen (menu mode 0, screen $0E, `boot_loader.md` sec. 5) offers
"New Game +" on a cart with a finished game, and the port does not. **MEASURED** = seen on the cartridge (logical oracle, from
power-on with a public battery); **READ** = the listing only.

## 1. The flag: `$30:7FE2`

* Set to FF by op `FF 9F` (C0/3E7C -> C2/8D63), Lavos beaten (`endings_inventory.md` sec. 1). The port writes it and stores the
  battery's file at once (`fieldSramSink`).
* Cleared by the blank cart's short circuit (C2/8053) and by the erase of the last save (C2/E8DA, with `$9392` = 08).
* It is the cart's, not a slot's: any save on the cart can be the source.

## 2. The screen (C2/E60B: E613 build, E61B list, E6AE the question, E705 the erase)

Build, C2/E7C3. The common list FF:C322 draws one "New Game" bar, window (2, 33) 28 x 4 with its text at column 13. With the
flag (C2/E7F9), FF:C36B draws over it:

    08 00 3E                      BG2
    04 8B 03 02 21 0E 04          window (2, 33) 14 x 4
    04 8B 03 10 21 0E 04          window (16, 33) 14 x 4
    08 00 4E  00 ..               BG3, the bar's text cleared
    06 15 00 05 01 00             text 15 "New Game" at (5, 1)
    06 26 00 12 01 00             text 26 "New Game +" at (18, 1)

Both windows are bright while the cursor is on row 3, both dim on a save's row (the band is by lines). MEASURED.

The list, C2/E61B:

* Up / Down as without the flag. Left or Right on row 3 (C2/E75D-E777) toggles the hand's X, `$9392` ^= 70: 08 "New Game",
  78 "New Game +", and plays sound 0. `$9392` is node 3's X in the graph at `$9380`, so it stays when the cursor leaves and
  comes back.
* A on row 3 (C2/E65D): the wipe C2/956E, `$7F0061` = 1, `$299E` = `$30:7FE1`, all three before the question. With the flag
  and `$9392` = 78: `$0D4C` = 0 (row 3 can no longer be stood on), C2/E841, substate 2. Otherwise the plain New Game:
  `$0414` = the first empty slot, 0 when none is.
* The question, C2/E841: `$0D84` = 1; text 3 of FF:CF3B, "Start using / which data?", at (4, 11) and (4, 13) of the buffer
  `$5000`, in the place of the summary window's clock, gold and count. The party window stays (C2/D399 skips the rest).

The question, C2/E6AE:

* Its first frame walks the cursor off row 3 (C2/E743) to the first save, and sounds.
* Up / Down go over the saves alone.
* A: `$79` and `$0414` = the row, `JSL FF/FAED`, then the list's own exit C2/E694 (F3, `$29AD`, C2/8320).
* B: sound 0, back to substate 1, `$0D4C` = FF, `$54` = 3, the text's rows cleared, `$0D84` = 0. The hand is on
  "New Game +" still. The wipe stays done; a save picked next loads over it.

A cart with the flag and no valid save would turn C2/E743 for ever (every one of the four rows is 0). READ. The erase clears
the flag with the last save, so only a damaged battery gets there.

The rule for the port: it does not hang there. With no save to choose, New Game + starts a plain new game. This is a deliberate
difference (the Orchestrator session's review, 2026-12-23).

## 3. What passes: FF/FAED

On top of C2/956E's new game:

1. `slot+0000`, 580 bytes, to `$7E:2400`: the bag (`$2400` ids, `$2500` counts) and the sheets from `$2600` with the
   learned techs, whole.
2. `slot+05B0`, 33 bytes, to `$7E:2C23`: the eight names and the gold.
3. `$7F01E0` = `slot+07E3`: who may learn magic (`B7_MAGIC_LEARNED_CHARS`).
4. For the characters 6 down to 0, the equipment of a new game (CC:0000 + 50 x character, offsets 29, 2A, 28, 27 in this
   order; Ayla has no 29) goes on through C2/8004 leaf 0A: the old piece into the bag (C2/8791), the new one out of it when
   it is there (C2/87D5).
5. Leaves 06 and 07: HP and MP full.
6. Bag slots 00..F1 whose item has bit 4 of `$7700,id` are emptied: 10 3D 42 50 51 52 54 79 7A 8B 90 AA B3 B5 D4-DC DE-E3.
7. `$7F01CF` = 10, the New Game + mark.

| passes | does not |
|---|---|
| level, experience, stats, techs and their points | the equipment worn (it is in the bag) |
| the bag, less step 6's items | the story, the chests, the doors: `$7F0000-01FF` but 01E0 |
| the names, and Spekkio's lessons (`$7F01E0`) | the party and the reserves (`$2980`: none, as in a new game) |
| the gold | the settings (`$2990..`: a new game's), the play clock, the save count |

Who reads the mark: `16 CF 10 86` in the scripts 1C (@0B95, the right telepod of 008) and 126 (@05CB). `$7F01E0` is read by the
scripts 26 and 11C.

MEASURED on three batteries (zophar/chrono-5 row 1, technoplaza/ct-state20 row 1, zophar/chrono-6 row 0): the seven steps
written out in Python give the cartridge's `$2400-$297F`, `$2C23-$2C55`, `$7F01E0` byte for byte. On zophar/chrono (level 63, 28917 G), against a plain new game from
the same battery, nothing outside the copies differs in `$2400-$2CFF` or `$7F0000-01FF` but `$29AD`, 01CF
and 01E0. The game then goes on as a new one: the reboot, "Battle Mode".

## 4. A cart without a finished game

`$30:7FE2` = 0: the single bar, no toggle, A starts the new game. This is what the port does today, on every cart.

## 5. In the port

* FF/FAED is `CtMenuSaveLoadPlus` (`src/menu_save.c`), over the wipe the caller runs. The gate C2/8004 is `CtVmC2Command`
  (`src/move.c`), so the equipment, the HP and the MP go through the code the scripts' ops use. The mark is
  `B7_NEW_GAME_PLUS`.
* Graded by the shadow (`ct.exe --shadow`, entry FFFAED): at the cartridge's own `JSL FF/FAED` the C runs on a copy of the same
  WRAM and battery, and every live byte is compared at the RTL. 54 of 54 matched: each valid save of every public and local
  battery with a finished game, as the source. Check `shadow-route-new-game-plus`.
* The screen is not ported: nothing calls the routine in the game yet.

What the screen starts from:

* `src/field_menu.c`, screen $0E: the list alone; `src/menu_load.c`: three saves and row 3, `$0D4C` always FF.
* `src/menu_save_pic.c` `CtMenuDrawLoader`: the bar comes from a baked tilemap (`ctMenuChromeLoaderTM`); a window from a ROM
  list has its drawer already (`mRomWindowCells`).
