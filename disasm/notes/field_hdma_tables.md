# FD/C2C1 — the field's HDMA table builder (native since 2026-10-18)

`JSL FD/C2C1` builds, once a frame, the eight HDMA channels' tables of ONE of two sets in bank $7F; the NMI's FD/C1EE
(field_window_wipe.md, "The channel") points the channels at the other set. Native in `src/core/room/hdma_table.c`
(`CtHdmaBuildNative`), called by `CtHdmaTableBuild` (src/core/room/ct_vm.c) at every site the ROM calls it. Before 2026-10-18 the
port ran the ROM's instructions translated (src/xlat/hdma_fd.c) on the vendored 65816 core; that translation is now ct.exe's
reference only (`--hdmafuzz`), and Belthasar does not link it.

## Callers (each with D = $0100, DB = 0, M = X = 1; the routine reads no register it does not set first)

| ROM | what | port |
|---|---|---|
| C0/00C7 | the field main loop, every frame | ct_vm_tick.c CtSceneTick |
| C0/00DE | the fades' frame (CtSceneReturnWaitFrame, ctXferStyleFrame C0/1770, C0/264F's 32 frames) | ct_vm.c |
| C0/0B28 | C0/2848, the location load's fade entry | field.c |
| C0/2824 | the menu / shop resume fade-in, the X-menu fade-out (C0/1949) | field.c |
| C0/0AFF | the battle's exit tail (D1/F4C0 -> JSL C0/0005), twice, with `$53` bit 7 set | battle.c |

## The routine (disassembled with a flow-following M/X-tracking pass: 1840 instructions, FD:C2C1-D52C)

```
C2C1 LDA $53 / BIT #01 / BNE C2D3
C2C7 LDA $26 / ASL A / TAX / JSR ($C2E5,X) / LDA #01 / TSB $53 / RTL     ; bit clear: SET B
C2D3 LDA $26 / ASL A / TAX / JSR ($C2DF,X) / LDA #01 / TRB $53 / RTL     ; bit set:   SET A
FD:C2DF  C2EB C995 CFCF | FD:C2E5  C847 CD0C D27E
```

`$0126` = the textbox window: 0 none, 1 top, 2 bottom (field_textbox_y_flip.md; C0/1985 `EOR #03` flips 1 <-> 2 and never
touches 0). `$0127` = its height 0..$28 (field_textbox_unpark.md: the open / close ramps step it by 4). Modes 1 and 2 with
`$0127` = 0 `BRL` into mode 0 (C995 / CD0C / CFCF / D27E). Set A's table runs on into set B's, so `$0126` = 3..5 under bit 0
set would reach set B's handlers -- the native port keeps that; past index 5 (set A) / 2 (set B) the ROM jumps into code
bytes, which no writer of `$0126` produces: the port builds nothing and the caller flips the bit (as before the builder).

Every handler: `PHB / LDA #7F / PHA / PLB / REP #10` -> an absolute operand is **$7F**:xxxx (the tables, `$0351`, `$3467..`,
`$22C0`), a direct-page one $7E:01xx (`$21`, `$53`, `$D9`, `$DB`, `$EE`), a long `$00xxxx` one $7E:xxxx (`$0127`, `$1D87..`,
`$1DF9`, `$1DFB`, `$1DFD`, `$0BE0`). Note the parity byte channel 7 reads is **$7F:0351** (`LDA $0351` under DB = $7F,
C439 / C477) -- not the wipe's DP $0300 counter $7E:0351. The fuzz below proves which byte the ROM reads (every byte of
both banks random): a builder reading $7E:0351 differs.

### The two sets

Set B's channel tables sit $2B8 past set A's; within a set the eight channel tables are $57 apart:
ch0 $0F80/$1238, ch1 $0FD7/$128F, ch2 $102E/$12E6, ch3 $1085/$133D, ch4 $10DC/$1394, ch5 $1133/$13EB, ch6 $118A/$1442,
ch7 $11E1/$1499. Entries are `<count> <addr16>` (these channels are indirect: FD/C1EE programs DMAP 44 43 43 43 44 41 41 40),
`00` ends a table. Per-set data pointers: ch1 $1508/$150C, ch2 $1510/$1514, ch3 $1518/$151C, the window wave $7F:1D27/$1DA7,
ch5 $17C8,$1890,$17D6,$18CA,$1534 / $1AC8,$1B90,$1AD6,$1BCA,$1536, ch6 $152C,$1530,$1538 / $152E,$1532,$1600.

### Mode 0 (C2EB / C847): no window
`64 p 70 p 00` (100 + 112 lines from one place) on ch0 ($14F0), ch1, ch2 (C4B5 / C52E: by the 8-bit `$1DFD`), ch3 (by the
8-bit `$1DF9`), ch4 ($1520), ch6; ch5 = `E4 $17C8 F0 $1890 00`; ch7 (C439 / C477) = `E4 a F0 b 00` with a/b = $18A8/$190C
or $17C8/$182C by $7F:0351's parity (set A: even -> $18A8; set B: odd -> $18A8). Then `$53` bit 7 (the battle's exit tail):
C401 / C95D copy the battle's six words $7F:3467..3471 into ch1..3's data and `$21` / $7F:22C0 into $152C.. (ch6's data);
else the field tail C5A7 / C6F7.

A channel the wave owns (ch2 by `$1DFD`, ch3 by `$1DF9`) is instead C34E / C4D7 / C550 / C8AA: thirteen `90 <wave>`
(16 lines each, repeat mode: one dword a line from $7F:wave..) and `00`.

### Modes 1 (C995 / CD0C, top) and 2 (CFCF / D27E, bottom), n = `$0127`, all 8-bit arithmetic
- ch0, ch1, ch3: mode 1 `07 p | 29-n p | 2n p2 | 64-n p | 1E p | 00`; mode 2 `64 p | 1D p | 29-n+1 p | 2n p2 | 29-n-1 p | 00`
  (p2: ch0 $14F4; ch1 $14F8 mode 1, $1500 mode 2; ch3 $14FC mode 1, $1504 mode 2).
- ch3 with `$1DF9` set (CA8A / CE01 / D0CA / D379): the same runs over the wave as a variable-length list at $1085,Y /
  $133D,Y -- CC5E / CCB8 split a run into `90` entries of 16 lines plus one `80|r` remainder, each pointed at the wave's dword
  `$EE & 0F` ($01EE counts the lines handed out, $01EF zeroed by `STY $EE`); the 2n run is a plain entry ($14FC / $1504).
  With a large n the list runs past ch3's $57 bytes into ch4's table, which is written AFTER it: the store order is kept.
- ch4: the box's middle lines from $1528 `n-1` (at most 10: `CMP #0A / BEQ / BCC`), $1524 for 2 lines (n <= 10) or 2n-20,
  $1528 again -- around mode 1's `07 / 29-n ... 29-n / 64-n / 1E` and mode 2's `64 / 1D / 29-n+1 ... 29-n-1`.
- ch5: mode 1 `87 $17C8 | (29-n)|80 $17D6 | 2n $1534 | (64-n)|80 D9 | C7 D9 | 00`; mode 2 `E4 $17C8 | 9D $1890 |
  (29-n+1)|80 $18CA | 2n $1534 | (29-n-1)|80 D9 | 00`; D9 = DP $01D9 (a word) = the running address, +2 a line of each run
  (`$01DB` holds the run's count).
- ch6: `.. | (2n-1)|80 ((28-n)&3F)*2+$1538 | 01 $1530 | ..` -- the box's per-line colour math (textbox.md).
- then ch7 and the field tail (modes 1 / 2 do not look at `$53` bit 7).

### The field tail (C5A7 / C6F7)
`$1D87 / 89 / 8B / 8D` (16-bit) -> ch1's / ch2's data; if the 16-bit `$1DF9` and `$1DFD` are both 0, `$1D8F / 91` -> ch3's
data; else the WAVE (C5E2 / C732): `$1DFB` += 1 (8-bit), X = `$1DFB & 3E`, sixteen `LDA $C0FF30+4k,X / ADC $001D8F /
STA wave+4k` (**no CLC**: the first ADC takes the carry ch7's `LSR A` left -- $7F:0351 bit 0 -- each next one the last
one's), sixteen `$1D91` at wave+2+4k, then `MVN 7F,7F` copies the 64 bytes to wave+$40. Finally `$21` -> $152D/$152F and
`$0BE0` -> $152C,$1530 / $152E,$1532. The offsets C0:FF30.. are the ROM's own table, read from the user's ROM at run time.

What moves the wave: `$1DF9` is a location property (restored by the menu's reload from $7F:1D26, C0/01FF); the End of
Time (Jackie's ch08 save, loc 1D0) has it. So has Death Peak's blizzard (loc 0F6), with fights, whose boot clears
it with the page (battle_boot.md, "The field's page under the fight"). `$1DFD` = $11 is set by the field effect `$0139` = 0C (C0/21EE's 12th entry,
C0/264F: `$1DFD` = 11, 32 frames of C0/00DE).

## Validation (2026-10-18)

- **Against the cartridge** -- `python tools/hdma_build_cmp.py` (check `field-hdma-builder-native-vs-cartridge-census`):
  `ct.exe --hookpc FDC2C1` with `CT_HOOK_DUMPCALLS` / `CT_HOOK_DUMPEXIT=FDC2D2,FDC2DE` dumps the oracle's (rule on) WRAM at
  every call's first instruction and at its RTL; `ct.exe --hdmabuildcmp` runs the native builder on each entry image:
  all 128 KB equal outside the stack page, and with the tables and DP bytes poisoned twice every byte the builder writes is
  the cartridge's. Ten drives -- the tent keeper's and the Naga-ette's boxes (mode 2), Mom's box flipped to the top
  (mode 1), the attract around loc 16E's wipe, the 07D demo battle's exit tail (`$53` bit 7, two calls a frame inside the
  NMI), the End of Time (wave on ch3 + tail), `$0139` = 0C (wave on ch2), the wave under both boxes (the run lists), and
  `$7F:0351` = 1 (poked: ch7's other pair and the wave's carry). **1487 calls, every one exact; 240k written bytes, none
  wrong.**
- **Against the translation, every branch** -- `ct.exe --hdmafuzz 40000 1` (check
  `field-hdma-builder-native-vs-translation-fuzz`): random 128 KB images (both sets, `$0126` 0..5 / 0..2, `$0127` 0..FF, the
  wave flags low / high bytes, `$53` bit 7, `$0351` parity) through both; the translation runs every path it lacks on the
  core (interp = 1), so it is the ROM's own code. 0 images differ; all 60 reachable branch keys of each of the six handler
  pairs. (300,000 images over three seeds, 0 differ, at the port.)

## Open
- **The indirect data is read live, one pass ahead of the tables (found 2026-12-07 with C0/264F; modelled in general
  2026-12-08).** The tables this routine builds are double-buffered: a pass writes the set `$0153` names and the NMI after it
  (FD/C1EE) points the channels at that set, so the picture drawn after that NMI has the pass's tables and shadows. The DATA
  an indirect entry points at is read line by line while that picture is drawn, and under the rule's infinitely fast CPU
  the NEXT pass runs whole at the top of vblank, before the picture's lines. The per-set data (ch1-3 `$1508-$151F`, ch6
  `$152C-$1537`, the window buffers) is the next pass's other set, untouched; the data both sets share is not: channel 4's
  `64 $1520 70 $1520 00` (TM / TS / TMW / TSW, DMAP 44 on `$212C`) and channel 0's `$7F:14F0-14F3` (BG1SC-BG4SC, DMAP 44
  on `$2107`). So the port's picture of pass N (its tables, its shadows) reads those bytes as pass N+1 leaves them. Their
  main-thread writers (a byte scan of every `STA $7F152x` / `$7F14Fx`): C0/21E1's entries (C0/2216-271B) at C0/00B1, the
  wipe op's completion C0/4070 / C0/4102 (ops FF 92 / 93) in the event runner at C0/00C4, the NMI's style arms C0/EAEB /
  EB0B (the NMI's, not a pass's), FD/C124 (the load) and CD/007E (the fight's). The completion is NOT preceded by a clear of
  its own in the same pass: in the pass of C3/01E4's 32nd call C0/22D8 still takes its 22DD arm (TMW / TSW 17), C3/023F
  clears `$0350` inside that call, and the op's visit stores 00 after it. MEASURED on the rule's cartridge, the attract's
  loc 01C (`ct.exe --monitor 7F1522:2,7E0350:1,7E0139:1 --from saves/attract_cena_inicial_rule.state --diff --writer`):
  `$7F:1522` = 1717 by C0:22E7 from f767, 0000 by C0:410A on f798; the attract has five such completions (f798 and f5399 op
  93, C0:410A; f2458, f3468, f7028 op 92, C0:4078), and the port's picture after each (cartridge f799 / f2459 / f3469 /
  f5400 / f7029) kept the wipe's last window column, 211 px (x 0 or 255, lines 0-210), without a look-ahead and with the
  C0/21E1-only one -- 0 px now. (In the story's iris wipes -- legs 54, 62, 71, 83, 85, 106 -- the 00 is C0/22C8's, C0/21E1's entry 2: there
  the op's own stores rewrite a 00 and change nothing; legs 71 f8884-8887 / f10328-10331 and 83 f9462-9465 are 0 px at -2
  with and without the look-ahead.) So the
  look-ahead is the next pass itself: ct_vm_ahead.c `CtSceneHdmaAheadFrame` runs `CtSceneTick` on a copy of the WRAM and the
  scene, from its head to the runner's end (nothing after the runner stores these bytes), once a field frame that ticked;
  `CtVmHdmaAhead` hands the picture's readers (field.c: TM / TS for the bake and the colour passes, TMW / TSW for the
  windows, BG2SC / BG3SC, and the per-line OBJ rule's tables) the copy's bytes, which are the live ones wherever that pass
  does not write. What the copy cannot have is the host's: the next frame's joypad (the copy's `$00F0`/`$00F1` and C2/8555's
  `$00F6`/`$00F7` read 0: the held pad unchanged), the VRAM DMA (none), and the SPC: a staged `JSL C7:0004` is not posted
  and the copy's pass ends at that visit (`CT_HDMAAHEADTRACE=1` prints `STOP-SND` for such a frame and `MISS` when the real
  next tick left the bytes other than the copy). The module state a tick keeps outside the WRAM is put back afterwards
  (ct_vm_ahead.c ctAheadStatics, vm_runner.c CtVmMoveStatics). The host state set before a tick is the next frame's on the copy: C0/2848's ramp test (2860
  `CMP #0F`, the sequence / gate-warp ends, the `$011E` skip) reads what this pass left, so field.c hands the copy the next
  frame's `loadFadeIn` -- a copy that kept this frame's skipped C0/21E1 on the frame after the ramp's `$0F` iteration
  (leg 86, cartridge f15185, C0:2439's first `$7F:1522` = 17: one MISS before, none now). The copy's one store into the
  shared script heap (vmTouchPush's `$7F:3781/3782` mirror) is put back, and while any `*TRACE*` switch is set its stdout
  and stderr go to the null device (its lines are not the game's). Still open, none seen in a picture: (1) the copy's pass
  ends at a staged sound JSL (`STOP-SND`: 56 frames on leg 86), though under the rule a post that does not park the CPU
  finishes its pass before line 0 -- a wipe completion after a sound visit in the same pass would be missed; (2) the copy
  latches no pad (`$F4`/`$F5`, `$FD`/`$FE` keep this frame's): no reader of them writes these bytes; (3) the look-ahead
  runs after a frame that ticked, not before a frame that will (a field's first frame after a hold reads the live bytes);
  (4) the NMI's style arms C0/EAEB / EB0B store `$7F:14F0` between the passes, and C0/179A's style frames take no
  look-ahead: the picture reads no 14F0 byte through it. MEASURED on the rule's cartridge, 0 px at the field's -2: leg 95's
  f83005-83010 (f83008, the frame `$0139` turns 0D: 26FA-271B's TMW 00 over the last circle -- 479 px at lag -1 when the
  port keeps the circle a picture longer) and leg 137's f66664-66670 (f66667, the first picture of C0/2589: TM 04 / TS 13 /
  TMW 17 while that picture's CGADSUB, channel 6's per-set data, is still 00 -- BG3 alone, black, and no sprite: field.c
  `g_objNoScreen`, OBJ on no screen that shows). The OBJ rule is decided a line at a time (`g_objNoScreenRow`): TM / TS are
  channel 4's per-line data and CGADSUB channel 6's, both per line under a text box (modes 1 / 2 above). Leg 160's
  pictures are byte-identical with and without the OBJ rule (its f15610-f20402 draw no sprite either way): it is no
  evidence for the rule. Every picture with a box open has lines without OBJ (FD/C1C3-C1E4: the box's lines take `$1524` =
  05 / `$1528` = 01 as TM, 00 as TS); on legs 03, 06, 08 and 17 (12,921 frames) the per-line rule and the frame-wide one
  give the same port picture on every frame, the cartridge's. Not measured: a picture where the per-line decision changes
  a pixel (a sprite on the box's lines outside the box's own pixels) -- none was found.
- field.c draws BG2 a line at a time from channel 2's table only over a tilemap 32 rows tall (BG2SC bit 1 clear): a limit
  of the drawer (scene.c draw_ring's line mode), not a condition of the ROM. A taller BG2 whose table rows differ keeps one
  scroll and prints `bg2lines: ...` once. No room in hand has it (`$1DFD`'s one writer is C0/2675, entry 0C, which stores
  BG2SC = `$1D7F` on the same frame, 2678).
- Nothing in the routine itself is open. Whether any location ever leaves $7F:0351 odd was not looked for (no state in hand has
  it: every real drive above had it even); the odd path is graded on the cartridge by the poked drive and by the fuzz.
- field_window_wipe.md ("The channel") and the comment over field.c fieldWipeWindow tie channel 7's parity to the wipe's
  counter `$0351` (C3/01E4 runs with D = $0300: that is **$7E**:0351). The builder reads **$7F**:0351, a different byte, so
  the two channel-7 pointer pairs never move with the wipe -- set A $18A8/$190C, set B $17C8/$182C -- which is what
  fieldWipeWindow's code already does (its "the two sets' POINTERS never move", measured). Only the prose is off; not
  changed here (field.c belongs to another stream of work).

## Source notes (moved out of the source, 2026-12-10)

From `src/app/field.c` (the HDMA walks).

* **Channel 5's table as the host reads it (fieldCh5Rows).** `$0153` bit 0 clear after the build = set A ($7F:1133),
  set = set B ($7F:13EB): the builder flips the bit after each set, and the window routines write the buffer of the set
  built next: `LDA $53 / BEQ` -> $17C8 (set A) / $1AC8 (set B). DMAP 41, indirect: `<count> <addr16>` entries, a count
  above $80 one word (WH0, WH1) a line for count - $80 lines, else one word held for count lines, 00 the end (the edges
  hold). Screen row y takes the table's line y (the window measured with the iris: the displayed window is the table
  written in the same frame). Mode 0's table is `E4 <buf> F0 <buf+C8*2> 00`, so this reads 212 lines of one buffer; a text
  box's modes 1 / 2 add their own runs.
* **The mod "fill the bottom lines" on channel 5.** A text box's lines take one word for all its 2n lines -- mode 1's /
  mode 2's `2n $1534`, set B's $1536 -- the box's own window, which takes BG1 and BG2 off the whole line under the box. A
  lowered box (fillBoxBegin) leaves the top of its band to the picture, so with the mod on those lines take the picture's
  window there: the line's own word of the buffer the table's first run hands out (`E4 $17C8 | 9D $1890 | .. $18CA`), as
  every line of mode 0's table does.
* **OBJ on no screen, per line.** TM / TS are channel 4's data and CGADSUB channel 6's, both per line in a text box's
  modes (FD/C2C1 modes 1 / 2: ch4 reads $1524 / $1528 on the box's lines, ch6 the box's gradient records $1538 / $1600 --
  CGADSUB 01 / 81, BG1's math), and CGWSEL ($0BDE) is the picture's. MEASURED on the rule's cartridge, playthrough leg
  137 (loc 1AD): the first picture of C0/2589 (f66667: TM 04 / TS 13, CGWSEL 02, CGADSUB 00 as channel 6 ships it) is
  all black, Crono's sprite too (406 px in the port).
* **The map lines' CGADSUB / COLDATA while the main loop is held (fieldShippedMath).** The builder FD/C2C1 copies `$0BE0`
  / `$0121` into the rows once a main-loop pass (C0/00C7, after the runner; FD/C6E5 / C835), so they are the live bytes
  except while the main loop is held: a song upload's `JSL C7/0004` inside a visit parks it for the frames the SPC needs
  and the NMI ships the last set built. MEASURED on the rule's cartridge, playthrough leg 104 (loc 12B's bridge): op 0xF1
  sets `$0121` = 3F / `$0BE0` = 17 on f89490 (the screen goes red on f89492) and puts E0 / 00 back on f89506, in the
  visit whose song command parks the main loop in C7/09E3 until f89543 (no `$0153` flip f89506-89542); set B keeps 17 /
  3F and the screen stays red until f89544 (53052 px a picture, f89525-89542).
* **The text's lines are the ones channel 4 puts BG3 on.** The window is BG1 (its gradient the fixed colour, channel 6)
  and the text BG3; FD/C2C1 builds channel 4's TM per line from $0127, and only the band's inner lines carry BG3 (TM 05,
  the edges 01), an inset the builder decides. So a line whose glyph rows sit in the band's edge vanishes while the
  window still stands. The host walks channel 4 as dma_doHdma does -- the set FD/C1EE programs ($0153 & 0F: 0 ->
  $7F:10DC, else $7F:1394; DMAP 44, mode 4 indirect, bank $7F) -- and keeps, per fb row (PPU line row+1, after the
  transfers of lines 0..row, as CtBattleLinesFill reads its channels), whether BG3 is on. The text is clipped by the window
  band like the window itself; the typewriter only fills the buffer (the upload beside fieldPadNmi).

* **The host's BG2 line scroll** (`src/app/field.c`). BG2's scroll is HDMA channel 2's (FD/C1EE: DMAP 43 on $210F, BG2HOFS
  twice and BG2VOFS twice a line, the table $7F:102E or $7F:12E6 by `$0153` as the other channels'). FD/C2C1 gives it
  one entry for the screen, or -- `$1DFD` set, C0/21E1's entry 0C alone (C0/2675) -- the window wave's thirteen runs
  of sixteen lines (hdma_table.c ch2): then each line has its own scroll, and the layer is its tilemap's words at it
  (scene.c CtFieldSceneSetBg2Lines: the entry uploads BG1's picture to BG2's tilemap and clears BG2SC's size bits,
  `$7F:14F1`: 32x32). Picture row r shows the table's line r, and the tilemap's line under it is VOFS + 1 + r.
  MEASURED on the rule's cartridge, playthrough leg 95 (loc 0AC, f82904-f83009): with these the wave's 106 pictures
  are the cartridge's to the pixel; with the line before (BG3's law above) 569-725 px a picture, with the other set
  354-361 on every second one. NOT DRAWN: the same table over a tilemap 64 rows tall (BG2SC bit 1). That is no
  condition of the ROM's -- the PPU scrolls any size a line at a time -- but a limit of the line mode's drawer
  (scene.c draw_ring wraps at 32 rows): such a picture keeps one scroll for the screen and says so once. No room in
  hand has it (`$1DFD`'s one writer is entry 0C, C0/2675, which stores BG2SC = `$1D7F` on the same frame).
  disasm/notes/field_hdma_tables.md, Open.
* **TM / TS as channel 4 ships them** (`src/app/field.c`). ...and screens: TM / TS as channel 4 ships them every frame,
  `$7F:1520` / `$7F:1521` -- FD/C1AD copies $0BD7 / $0BD8 there only inside FD/C124 (the load's C0/28A1), so a later
  write of the shadows alone is not on the screen. MEASURED on the rule's cartridge, playthrough leg 114 (Mt. Woe's
  summit after Giga Gaia): the fight's return re-decodes the header into $0BD7 / $0BD8 = 13 / 00 (C0/0914,
  C0/A429-A459, f67797) while `$7F:1520` keeps 12 -- TM 12 on every line (`ct.exe --hdma`): BG1, the boss's body, is
  off the screen; the port drew it from $0BD7 (38436 px on f67950).
* **The picture's scroll is the shown set's word** (`src/app/field.c`). (No clamp to the canvas: the VM's camera is the
  ROM's, bounded by the scroll mask the location record gives, and a mask may run past the map -- loc 1B0's record
  says 64 rows on a 32-row map. What shows there is the map again; fieldBaseAt wraps every canvas read below.) The
  picture's scroll is the HDMA table's word, not the live camera: BG1's HOFS / VOFS reach the PPU through channels 1 /
  2, whose data FD/C2C1's tail (C5A7 / C6F7) copies from $1D87 / $1D89 into the set it builds ($7F:1508 / 150A, set B
  +4; `$0153` bit 0 set after it = set B built last). A frame whose main loop never reaches C0/00C7 (e.g. a sound post
  holding the CPU in C7/09E5) keeps the last set on screen while the camera code before it already stepped. The camera
  is drawn where the shown word puts it.
