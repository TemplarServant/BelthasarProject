# A fight's picture: what the NMI uploads against what HDMA reads live

Status: MEASURED on the rule's cartridge (2026-11-13, the forest recipe's twin `saves/battle_re/forest_holdleft_pre.state`,
120 frames left into the Hetakes, L + R held from f350); the port's change is described in sec. 3.

## 1. Two latencies in one picture

Numbering: a `--monitor` row r is WRAM after frame r + 1; `--peek` picture N is the picture drawn during that frame
(so picture N is drawn while row N - 1 is being computed).

| what | the cell (row r) | first picture | latency |
|---|---|---|---|
| a walker's foot (`$1D0F..`, CF:F9CE; the travel CF:F13F) | f849, f850, f853 ... | f851, f852, f855 ... | r + 2 |
| the OBJ palettes' fade page (`$0598` acc -> `$7E:2320..`) | f999, f1001 ... | f1001, f1003 ... | r + 2 |
| the strip's image (a menu pass's post) | the pass's row | two pictures later | r + 2 |
| the BG palettes' fade page (`$05A4` acc) | f1000, f1002 ... | f1002, f1004 ... | r + 2 |
| the layout's other side (`$CA22`, D1/FE4C's install) | f704 (GATO, the Y press) | f706 | r + 2 |
| a pose the main loop sets (a Hetake's cell, the idle cells) | -- | a picture after its foot's | r + 3 |
| the mosaic `$BE9A`, lines below the cut | f999 | f1000 | r + 1 |
| the mosaic `$BE9A`, lines above the cut | f999 | f1001 | r + 2 |

Why. OAM, CGRAM, the strip's tiles and the animated BG tiles are UPLOADED: the NMI at the head of a frame ships the
mirrors the frame before filled (CF/E300-E330 the OAM mirror $00:0700 x $220, CF/E334-E3C0 the strip's posted image,
CF/E3C0 the CGRAM page; the IRQ's line-211 DMA the tiles), so what frame F computes is on the screen in F + 1. A
register HDMA feeds from a WRAM shadow is READ during the frame itself: the service writes the shadow on line 64 (the
line cut), the run of the next table entry below it reads the new value, and the lines from there down show it in the
frame it was computed in. So in one cartridge picture the sprites, the palettes, the strip and the tiles are a frame
OLDER than the mosaic, the bands' contents and the effect registers of the lines below the cut.

And the OAM mirror is not filled at the frame's end. The frame service (CF/E73B-E780, `JSL`'d by the NMI after its
line-64 wait) runs, in this order:

    CF/E748  JSR CF/EFAF        the walk stepper (feet)
    CF/E74B  LDA $A013 / BEQ    in an action: CF/EC78 (the action's walkers), CF/ECC2 (the effect objects),
                                CF/ED18 (the afterimage's record), CF/E781 (the popups)
    CF/E75C  LDA $AA63 / BEQ    JSR CF/F9D3, the part link
    CF/E764  LDA $A028 / BNE    else CF/E778 JSR CF/E83A: THE COMPOSE -- the OAM mirror
    CF/E77B  STZ $9E            (the main loop's wait C1/007E ends: its iteration runs after this)

so the mirror holds the feet the movers of ITS frame wrote and every cell, pose and offset as the main loop of the
frame BEFORE left it: a pose is one picture later than a foot.

## 2. The port before

The port composed a fight's picture at the end of its frame from the live state: the combatants (feet and poses
alike), their fade factors, the strip's image and the room's animated tiles from row P -- its picture P the cartridge's
P + 2 for a foot, P + 3 for a pose -- and the HDMA-fed registers from row P below the cut and P - 1 above it (the
cartridge's P + 1). What it already latched at its NMI head (the message strip's half upload, the CGRAM page, the
effect's OAM cloud, the hand, the bracket, the palette rows `objPalShown`, the dither level) sat with the HDMA class.
So inside one port picture the combatants and the strip stood a frame AHEAD of the mosaic, the message band and the
arena's palette, and the poses two. A single picture always fitted the cartridge at SOME lag, which is why the
single-picture checks never saw it (each takes its best lag); frame by frame at ONE lag:

| | whole frames identical at port -1, before | after |
|---|---|---|
| the forest's fled fight f172-f1140 (969) | 688 | 968 |
| its flee f840-f1140 (301) | 250 | 301 |
| GATO idling f600-f840 (241) | 104 | 241 |

## 3. The port now

`battleOamCompose` (battle.c) copies the host and its WRAM page where the ROM composes: after the tick's service-side
steps -- the action's engines (battleAdvanceAction), the stepper, the part link -- and before its main-loop iteration,
behind `$A028` (h->composeHeld). A frame whose path has no such point (the boot, a blocked exit, a stalled main
thread) composes with the state it leaves. One part of the port's service-side call is the main loop's in the ROM: an
action's script and its pose machine (C1/423A -> C1/42C4, publishing through C1/4307 `JSR C1/1C4A`), which
battleAdvanceAction steps with the engines. The poses it sets (`$9907..`, `ascPmPose`) are put back as the frame
before left them (battleOamPosesBefore / battleOamPosesKeep): the forest's Hetake publishes `$990A` = 03 on row f439
and its new cell is on the cartridge's picture f442. So are, each measured on the forest's command phase (the check
`battle-picture-seq-forest-commands-vs-cartridge`, 486 -> 541 of 541):

* the ground shadow's flag, ops D0 / D1 `$A5D8,X` (h->ascShadow), read by the compose's CF/EA8A: the Hetake's new cell
  on f442 and the shadow under it on f443 (the hop's offset `$A4AF` is the service's own, CF/F158-F18B);
* the damage numbers, spawn and rise: ShowDamage (C1/5B3B-5CD4) spawns them and CF/E781 steps their rows in the
  staging table `$922E..`, not in the mirror -- `$A3D2` 01 on row f520, the number first on picture f522, its bounce
  on f527-f533, gone on f579 (field.c draws them from the copy too);
* the foot a script's teleport writes (ops 19 / 1A / 1B end in C1/561F `STA $1D0C,X / STA $1D23,X`): a slide's steps
  are the service's (CF:F13F / CF:F149) and stay the frame's, the snap to the goal after them is the script's -- the
  Hetake back from its hop, `$1D27` 5E on row f714 (the step) and 5F on row f715 (C1:5639), the mirror's on rows
  f714 and f716: pictures f716 and f718 with a held picture between them (gOamPosScript marks the feet a teleport
  wrote).

The boot is on the same diagonal since 2026-11-13 (the check `battle-picture-seq-forest-boot-vs-cartridge`, 97 -> 127
of 127; the forest's f231-f278 had been a frame or two AHEAD): the entrance ladder's stepper C1/369A is the main
thread's too (C1/3686's loop waits a frame and calls it; it publishes through C1/1C66 -- `$9907` 30 on row f244,
Crono's ready cell on picture f247), so its poses, and the ladder's own copy of them, are put back like a script's;
the band's seed stands a whole frame and its settled tables are the V-IRQ's install (battle_hud_band_anim.md
sec. 9).

`battleOamUpload`, at the next NMI head beside the other shown-latches,
hands the copy over (its feet and its fade factors `palK` are the frame's own: the port's compose point is past its
movers and its objslot service, as the ROM's is past CF/EFAF). `CtBattleOamShown` gives the picture that copy, with
the host's own "as uploaded" members -- the palette rows, the dither level, the effect objects, the hand, the bracket,
the cloud, CGRAM, the strips -- taken from the live host, where this frame's NMI head has already put them. The
afterimage's entries stay the copy's: the trail is drawn with the body it trails. The single-victim view of a
script's white flash (flashTarget / fxFlashPal) is live with its mask while a script owns the flash: both project
the uploaded `$993C` (objPalShown), and the copy's pair kept the victim white a picture after the mask went (the
forest: `$993C` 08 on row f457, 0A on row f473; white on the cartridge's f460-f475).

field.c draws from it:

* the combatants (battleCombatantsRender: cells, poses, positions, fade);
* the strip's image as the frame before left it (`g_bStripShown`, copied before the tick on CD/088D's gates:
  `CtBattleNmiUploads` -- not the boot's NMI, not with `$CE0F`, not under the pause);
* the room's animated tiles a frame after their step (`g_bTileStepPend`: the arena is re-baked with a fight's tile
  step on the next frame);
* a layout's other side a frame after its install (battle_fx_lines.c `CtBattlePictureTables`: the nine tables and the `$CA22`
  that D1/FE4C's `$CA21 != $CA22` branch replaced are swapped into the page, and into that frame's line-cut copies,
  around the compose of the install's own frame -- battle_hud_band_anim.md sec. 5's law, "installed on N + 1, on
  screen at N + 2").

The mosaic's rows, the effect layer's tables, the bands and everything the live host latches at its NMI head are read
as before. The headless battle shots (CT_BATTLESHOT, the frame canaries) compose as before: they are not pictures of a
frame the cartridge shows.

A fight's picture is now ONE diagonal: port P = the cartridge's P + 1 (the field's stays P + 2). Tools that graded a
fight's uploads at P + 2 moved: tools/battle_strip_upload_cmp.py (every thumbnail identical again, at P + 1), the
attract's pairs (07D + 2067 -- its RAM runs at + 2068, measured on `$9931` / `$A013` / `$993A` under the rule -- 0AD and
087 + 2066; the Ice Sword's afterimage frames are identical WHOLE on 087's diagonal now).

What got better beside the table above: the Y press (tools/battle_window_side_cmp.py) 24 -> 0 of 140 thumbnails
differing; GATO's entry 2 -> 1 of 88; the Hypno Wave 147 -> 128 differing frames; GATO's song 583-590 -> 443 px on the
frames where the singer's cell led the spotlight.

## 4. Open

* **The fight's last picture** (2026-12-26). A field's picture stands two frames from the port's number and a fight's one, so at the end of
  every fight the cartridge shows one picture more: the fight's own, on the frame after the hand-back (`$1DF9` = 01 again; Death Peak f997 run
  away from, f2065 won). The port goes from the hand-back's picture to the field's first. Every picture it shows is the cartridge's, in order;
  the one missing lasts one frame. It is the distance to the screen, the same on main, not a drawing: left as it is
  (battle_boot.md, "The field's page under the fight").

* (Not a difference: the forest's f173, the one frame of f172-f1140 that is not the port's a frame earlier, is the
  FIELD's last picture -- on the field's diagonal, the port's f171, as f172 is its f170. The fight's own pictures
  start on f174, whole from there.)
* The OBJ priority a script's op D9 / DA writes (`$99B5,X`, C1/753A / C1/7579) is the main loop's too: the forest's
  `$99B9` 30 -> 20 by C1:7598 on row f717, the mirror's attribute `$0733` 32 -> 22 on row f718. The port takes it with
  the frame; no measured picture shows the difference yet (nothing over the Hetake there), so it is not changed.
* (Read wrongly before, for the record: "the choosing PC's head under L + R", f520-f545, was the damage number over
  it a frame early; "a cell's tiles", f442, was the ground shadow's flag. Both are sec. 3's now.)
* (CLOSED 2026-11-13, kept for the numbers.) GATO's fight left alone, f230-f1600 at one lag: 1184 of 1371 at ef43df7
  -> 1368 of 1369 (f232-f1600): the song's 443 px were the arena's PRIORITY TILES, repainted over the sprites from the
  raw tile and not from the arena as composed (the beam's math on the canopy and the tent's edge), and the single
  frames were the pennants' tile steps drawn at once on a frame that re-bakes the arena (a fight's tile DMAs are
  held a frame as DMAs now) -- check `battle-picture-seq-gato-song-vs-cartridge`. Left then: f1316 (33 px on the
  strip's lines 183-190), a gauge's repaint a frame late -- CLOSED the same day, the effect teardown's menu pass.
  Every CD/0453 frame after its first ends in CD/3E75 = `JSR CD/3E7D` (the NMI) and THEN `JSL C1/0012` (C1/10E3), so
  the request the service raises is consumed in its own frame: `$993A` 01 on row f1306 (CF:E748; the entry's frame
  has no pass), 00 on f1307 (C1:10EB), and rows f1310 / f1314 / f1318 / f1322 / f1326 read 00 with the pass's post
  flags up (`$A0` 80, `$99E2` 01); the gauge tile `$0DAA` goes 78 -> 77 on row f1314. The port stepped the main
  loop's CD/0009 at the head of its tick and made the pass there, ahead of the frame service: a row late (the tile on
  f1315). A first try moved the pass and turned playthrough leg 65 DIFFERENT, which looked like a regression and was
  taken out; the leg's sound said otherwise. The cartridge's cursor blips `19 00` reach the APU the frame after the
  row their request is raised on (f33322 / f33334 for `$9931` 04 / 10 on rows f33321 / f33333, inside the teardown
  of rows f33318-f33338), and the port's trace has every blip of the leg one frame number ahead of the cartridge's
  EXCEPT the six a teardown's pass made (f33322 / f33334, f37959 / f37971, f43178 / f43190), which sat on the
  cartridge's own number: a frame late. With the pass past the service (battle_nmi.c g_fxTdPassDue, the tick's `fxTd`
  branch, where the action freeze makes its own) the rows, the picture and the six blips are the cartridge's: GATO
  left alone 1669 of 1669 (f232-f1900), check `battle-picture-seq-gato-song-end-vs-cartridge`. Leg 65's fights then
  release their exits on another step of the SPC's fade -- the in-fight rows and every trace line are the same to the
  module's exit, and the exit's poll reads `$2141` 01 01 00 where it read 02 02 01 01 00 (control back f68297 /
  f69712 / f80719 / f80873 / f80968 for the cartridge's f68301 / f69711 / f80718 / f80872 / f80966; before: f68299 /
  f69711 / f80718 / f80872 / f80966): the fade lattice of battle_exit_fade_poll.md, the class closed as timing on
  2026-11-07 (playthrough_leg_ledger.md, leg 65). The entry before these fixes:
  GATO's fight left alone, f230-f1600 at one lag: 1184 of 1371 (918 of the 1171 to f1400 before the boot's fixes and
  the ladders' gate, battle_draw.c battleGatoRender: a scripted action shows the published pose only -- check
  `battle-picture-seq-gato-first-attack-vs-cartridge`). Left: one frame of the song's pre-roll, f1018 (436 px, not
  looked at), and the song's lit window f1049-f1230, 443 px a picture at the cone's top -- lines 0-14 between
  x 150 and 185, where the cartridge's beam reaches the top of the screen and tints the tent's edge and the port's
  does not (f1050, f1058, f1066 and f1082 have 842-884 px, not looked at). The beam is BG3 TILES there, not a window: the
  cartridge's lines 0-160 of a lit frame are one band (`--hdma` at f1093: TM 13, TS 04, CGADSUB 03, BG3's scroll
  (985,123), no window enabled), so the port's BG3 map lacks cells of the rows those lines show (map rows 15-16, about
  columns 13-18). Not derived: who writes them.
* (CLOSED 2026-11-14.) The layers' own scroll under a fight, measured on playthrough leg 92 (Flea's fight, loc 0AD:
  the starfield drifts on BG2, a layer built from the map, `$1D35` 02). The drift is the field's C0/2C41, still running
  under the battle (D1/E7E3 `JSL CD/0C89`): it steps `$7F:346B / 346D` and stores them in the arena's words `$2C74 /
  $2C76` (C0:2C88 / C0:2CD6) -- AFTER the same NMI's CD/06B4 filled the scroll records from them, so the record
  `$BD09` of a row is the counter of the row before (`$2C74` 0DE4 / 0DE6 / 0DE8 and `$BD09` 0DE2 / 0DE4 / 0DE6 on rows
  f37196-98; the port's rows are the same). (`--hdma` from the cartridge's state of f37196: BG2's scroll is 482 on
  line 0 and 484 from line 1 of the frame it traces.) The port's picture placed the layer on the live counter: at
  the fight's lag the starfield was one step (2,1) ahead of the sprites -- 4362 px on every picture of that fight,
  where a lag further only Flea differed (442 px). The layer is drawn by the TILEMAP RING (scene.c RingOv: its
  scroll is the counter field.c hands CtFieldSceneSetRing), not by the map's offsets -- moving those alone moves a
  sparse under-layer of 283 px and nothing else, which cost a wrong turn. Both take the counter the records were
  filled from now (battle_effects.c CtBattleArenaFillWords, field.c g_bDriftAdj; the same words are
  CtBattleLinesFill's base, so a drift's step is not read as a shake): f37200 is 0 px at the fight's lag.
  The exit's tail is not the fight's diagonal: its NMI D1/F4C0 writes the six scroll registers from the words
  themselves (D1/F4F5-F545) and then drifts, and its pictures are the field's (CtBattleTailFrame drops the fill's
  words). The attract's demo fight in the same room shows the switch: port f4188-f4198, the HUD's close, are the
  cartridge's f2121-f2131 to the pixel, and from f4199 the field's pairing (f2133 on) -- they were up to 1024 px off at their best pairing
  before, and `attract-0ad-hud-close-no-blink-vs-oracle` grades the whole picture of f4196 now.
  Check `field-picture-starfield-drifts-with-the-records-vs-cartridge`. (The room's palette cycles under a fight:
  not measured this way yet.)
* The frame after a side's install shows ~80 px on the lines above a top strip (GATO, f706).
* (The effect objects are measured now: sec. 5.)
* (CLOSED 2026-11-13.) The ground shadow's place in the OAM. CF/EA8A is the LAST thing of a combatant's entry (CF/E906,
  after its cells): behind its own combatant, in front of every entry after it, and an OBJ of the fight's priority
  (`$A5E3 | $9F46`) against the BG layers. The OAM at f458 of GATO's won fight is Crono's cells 4-7, his shadow 8
  (tile 002 at (126,136)), Marle's cells 12-15, a number's row 16-19, GATO's 20-31; at f15000 of playthrough leg 95
  Magus's cells 16-19 and his shadow 20 (tile 002 at (112,107), attribute 32; his script's D0 sets `$A5DB` on row
  f14190 and nothing clears it), on the floor's BG priority tiles. The port laid every shadow beneath every combatant
  and recorded no OBJ priority for its pixels, so the pass that repaints the arena's priority tiles over the lower
  sprites painted the floor over Magus's shadow: 42 px on every picture of his fight from there (the audit's 235
  differing samples of that leg). fight_figures.c battleShadowEntry lays each shadow in its entry of the walk with the
  attribute's priority; check `field-picture-shadow-over-the-priority-floor-vs-cartridge`. No measured picture has
  a shadow over a combatant behind it (the order's other consequence).
* CD/088D's gates on the OAM upload (`$CE0F`, `$CD02`) are the strip upload's own; no measured frame has them set
  while a sprite moves.

## 5. 2026-11-13: a fight with the party attacking (GATO's, won)

The sequences of sec. 3 are fights left alone or run away from. GATO's fight with A mashed (four frames on, four off:
Crono's and Marle's attacks until he falls, the results, the exit) is 1975 pictures, f232-f2206; 1923 of them were the
cartridge's at the fight's lag. What the other 52 were:

* **A damage number is its combatant's.** The compose walks the sorted list front to back; a combatant's entry is

      CF/E8D4  JSR CF/EDB8      with $A3D1 set (ShowDamage): JMP CF/EE9F -- LDA $A3D4,X / BEQ none, the size bits
                                $92DD,X, the four OAM entries of $922D + 16 * cmb
               ...              (else: the effect objects marked 80, or the status icon CF/EE2C)
      CF/E8F1  JSR CF/EB94 / CF/E8F4 JSR CF/EAC5     its cells
      CF/E8F7  JSR CF/EDF7      the effect objects marked 40
      CF/E906  JSR CF/EA8A      its ground shadow

  so the number's row is the entry's FIRST OAM: in front of its own combatant, behind every combatant the list has
  before it. OAM at f448 (Crono's first hit): Crono's cells 4-7, Marle's 8-11, the row 12-15 (`1` `7`: tiles 191 /
  197, attribute 31), GATO's 16-27 -- Crono stands in front of GATO for the swing and covers the number. The port
  drew every number over every combatant (f448-f456, f1468-f1478, f1947). fight_sprites_fx.c battleFxPopupRender, called from
  battleCombatantsRender's walk (battleFxPopupEntry).

* **A script's point on an effect object is a picture after a mover's.** Marle's bolt is effect object 0. Its point
  `$A240`, row by row, with the writer:

      f1906 A0  CF:F4EA   f1907 90  CF:F4EA   f1908 80  CF:F4EA      the mover, in the IRQ chain ahead of the compose
      f1909 B0  C1:565F                                               the script: C1/561F's object branch (C1/5652)
      f1911 A0  CF:F4EA   f1912 90   f1913 80

  and its OAM entry (x = point - 8): 136 on picture f1909, 120 on f1910 AND f1911, 168 on f1912, 152 on f1913, 136 on
  f1914. A mover's row r is on picture r + 2; the script's is on r + 3 -- the main loop runs after the frame's
  compose, as with a combatant's foot (sec. 3). The port showed both at r + 2: the bolt back at the bow a picture
  early (f830, f1911). battle.c battleFxPosScriptMark keeps the point of before a teleport (ops 19 / 1A / 1B on a track
  >= 8) for that frame's capture. (C1/5652 also zeroes the points' high bytes: ops 1A and 1B do it now, as 19 did.)

* **The shot's spark and rings are those objects.** field.c drew a baked copy beside them -- one capture's tiles 12E /
  108 / 10C / 10E on a schedule of the action's frames, at GATO's anchor + (38,-8): a streak and then a ball at
  (150,62) the cartridge does not have (its OAM at f1920 holds ONE effect sprite, tile 108 at (120,68), and none at
  f1926; `$A1B0 / $A1D8` equal on both sides on every row). f1917-f1931. Removed.

* **The exit's fifteen waits make the menu pass** (no picture of this fight shows it; the rows do). CD/039E is the fade's
  post and `LDA #0F / JMP CD/3E3B`: fifteen CD/3E75, each the NMI and then `JSL C1/0012` = C1/10E3. `$993A` reads 01 on
  row f2149 and 02 on f2153 (CF/FBE5's waits make no pass), 00 on f2156-f2172, then 01 .. 04 on f2173-f2185 (CD/0516's
  waits are CD/3E7D's). The port made none: 01 .. 0A. Found on playthrough leg 65's fight ending at f68168 (the
  `--cputrace` of that frame: CF/FCE9 `JSL CD/0006` -> CD/03D3 -> CD/03AB `JSL C7/0004` -> CD/03B1 `JMP CD/3E3B`).
  battle_exit.c battleFleeStageTick, stage 2; `tools/battle_rows_cmp.py` compares rows.

With them the fight is 1975 of 1975. Checks `battle-picture-seq-gato-won-vs-cartridge` and
`battle-rows-gato-won-exit-vs-cartridge`.

## 6. 2026-11-14: a seat shows the tiles it has in VRAM (the ladder's last pass)

The picture of a PC is not its published pose `$9907,X`: it is the tiles the seat has in VRAM. Two routines:

    C1/1C4A   the builder: LDA $967B / CMP $9907,X / BEQ RTS / STA $9907,X, the record's address
              ($1C78,X + pose * stride), its tiles from the sheet [$1C57,X] into the seat's buffer (CC:F941: $7E:64AD,
              $67AD, $68AD for the seats, $6BAD.. for the enemies)
    CF/E3F8   the NMI's upload: LDA $A013 / BNE skip / LDA $E5 / BNE upload -- ONE group a call, by $A4, then
              INC $A4 (mod 4):   group 0  $7E:64AD x $100 -> VRAM word $0080, $7E:66AD x $500 -> $0180   (the seats)
                                 group 1  $7E:6BAD x $500 -> $0400, $7E:71AD x $100 -> $0700
                                 group 2  $7E:70AD x $100 -> $0680, $7E:72AD x $500 -> $0780
                                 group 3  $7E:77AD x $400 -> $0A00
    CF/E481   ...and after it, on `$A012` = 1, the one combatant `$9679` (a script's publish: $A654 / $A6AC / $A680,X)

In the main loop a group's poses are built in the iteration whose NMI uploads that group (the `$A4` scheduler), so a
published pose and its tiles go together and the port draws the published pose. The entrance ladder is the exception:
C1/3686 calls its stepper C1/369A 64 times (`LDA #40 / STA $5DC9`), alternately `INC $E5 / RTS` -- that frame's NMI
uploads group 0, `$A4` being 0 -- and a build pass that ends `STZ $A4 / STZ $E5`. The 64th call is a build pass, and
the loop leaves through C1/3695 `STZ $E5 / STZ $A4 / RTS`: what it published is in `$9907,X` and in the buffer, and
on the screen only when group 0 is next uploaded.

Measured on the rule's cartridge, playthrough leg 137 (the fight on Death Peak's summit, Magus on seat 1): his ready
window publishes 5B on row f9133, 5C on f9153 and 00 on f9167 (C1:1C69) -- the last pass. `$E5` reads 0 from there to
row f10138 (CF:FCBC, the exit's CF/FBE5) and `$A4` steps on f10139 (CF:E479). VRAM words $0200-$02FF (his tiles
020-02F) are the same at f9160 and f9180; the pictures f9168 .. f10139 show the 5C -- his cape spread -- and f10140 the
record 00. The port drew the 00 at once: 301 px a picture for 970 frames (the audit's legs 135 and 136 the same).
battle_boot.c gPcTileHeld keeps the pose a seat's tiles still are, from the ladder's last call to the next group-0 upload
(or a script's publish for the seat); check `field-picture-ladders-last-pass-is-not-uploaded-vs-cartridge`.

Not modelled: the enemies' groups (1-3; an enemy's buffer can straddle two groups, cmb 6's $70AD-$73AC is in groups 2,
1 and 2), and a main-loop publish that misses its group's upload -- no measured picture shows either.

## 7. 2026-11-14: a layer's priority tiles shake with it

In a fight BG1's and BG2's scroll is the battle HDMA's (channels 1 / 2, tables `$C894` / `$C8C1`, indirect, a record a
line): CD/06B4 fills the records `$BC89..` (BG1) and `$BD09..` (BG2) from the arena's words `$2C70..` and the shake.
The port draws the map through each row's record less the staged scroll (battle_fx_lines.c CtBattleLinesFill, field.c
arenaD). The pass that re-draws the map's priority-1 pixels over the sprites -- and the one for BG3's -- sampled the
canvas at the unshaken place, so under a shake the priority tiles stood still while the rest of their layer moved.

Measured on the rule's cartridge, playthrough leg 102 (the Tyrano Lair's hall, loc 12A; the arena's words are staged
on row f6026):

    rows f8309-f8401   `$47` takes a new amount 0-7 every two to four rows (05 on f8309, 04 on f8312, 01 on f8314,
                       07 on f8318, 06 on f8320, 01 on f8322, 03 on f8324 .. 07 on f8398, 01 on f8400), and the
                       records `$BC89` / `$BD09` are (00B0, 0040 + amount) from the row after; the port's
                       records are the same on the same rows
    tables             `$C894`: A0->BC89 x5, 30->BEA3, 84->BCC9 (f8404); with a message box up, 88->BC89, 18->CA06,
                       A0->BC89 x4 .. (f8342): lines 0-7 on the records, lines 8-31 on the box's own
    VRAM               identical on f8342, f8344, f8346, f8350, f8352
    pictures           the skull door at the top of the hall (x 98-125, y 0-30; BG, no OBJ there) is at a new height
                       on every picture; against the port's, cartridge(x, y) = port(x, y + 7) on f8400 (amount 7),
                       + 3 on f8394, + 1 on f8396, + 0 on f8398

The door is the one thing in that view that shows it: the hall's floor and walls are the priority-0 tiles the port
already moved, and the walls are vertical stripes. 132-624 px a picture on f8340-f8400, every second one measured (0 px
on the five whose records hold no amount: f8350, f8352, f8358, f8388, f8398) -> 0 px on all 31; f24300 of the same
leg, another fight, 2201 px -> 0.
Both passes sample through arenaD now; check `field-picture-priority-tiles-shake-with-the-arena-vs-cartridge`.

(`$47` itself reads 0040 + amount in the port's WRAM where the cartridge keeps the bare amount there and the sum in
`$4B` / `$4F`. Not looked at.)

## 8. 2026-11-14: the last row of a band is its own band's

The battle's HDMA tables are bands -- an entry a band, `count -> record` (bit 7: a record a line). The core steps a
channel to its next entry in the update of the entry's last line (snes/dma.c dma_doHdma: `repCount--`, then
`(repCount & 0x7F) == 0` loads the next entry and sets `doTransfer`), and that entry's first transfer is on the line
after; a row is rendered with the transfers of lines 0..row (snes.c: the line at h 512, the HDMA at h 1104). So on the
last row of a band the table pointer is already the next band's and the registers are still this band's.

battle_fx_lines.c btFxRead (now CtBattleLinesFill) asked the pointer (`ch[i].base`) whose row it was: the last arena row above the top HUD read as
the HUD's and was left out of the effect's compose (and the HUD's own last row read as the arena's, where the strip's
renderer covers it). It keeps the base of each channel's last transfer now (`from[]`).

Measured on the rule's cartridge, the attract's fight in Magus's castle (loc 07D, Frog Squash; cartridge f4828 = port
f6895, the fight's pairing):

    channel 1 `$C894`   88->BC89 30->BE9F 88->BCE9 A0->BC89 x4 94->BC89          (BG1's scroll; channel 2 the same on BD09)
    channel 4 `$C91B`   08->BE8D 30->C02B 54->BE8D 48->BE8D                       (TM TS TMW TSW)
    channel 5 `$C948`   88->BB05 B0->C02F A8->BBE5 E0->BB05 94->BB05              (CGWSEL CGADSUB COLDATA SETINI)
    the ramp `$BB05`    .. 82 80 40 42 44 46 48 4A 4C 4E .. (COLDATA, a record a line)
    rows 6 / 7, x 38    (0,14,0) / (0,16,0): the effect's BG3 pixel under the ramp's green, two more a row
    the port's row 7    (2,2,2), the room -- 134 px of the row (132 on f4827, 112 on f4829)

Port f6892-f6910 were 102-148 px each and f6962-f6974 10-90 px: 0 now on all but f6889-f6891, where 26 / 68 / 112 px
are left on rows 0-7 -- the ramp's green one step (2) off on the effect's first three frames (cartridge 26 for the
port's 28 on f6889). OPEN: not looked at. Playthrough leg 59 f5100 (10 px of row 7, a Fire being aimed): 0 px.
Check `attract-07d-effect-reaches-the-row-above-the-hud-vs-rule-cartridge` (the whole picture of port f6895, which
is under a shake too: sec. 7's 612 px).

## 9. 2026-11-14: an item's user is drawn from its script's poses

The port keeps a baked ladder for seat 0's physical swing (battle_action.c battleSkeleton -> `fxAtkPose`; field.c
battleAttackRender draws it and the stance pass steps aside), and battleSkeleton left it only for a tech
(`actTechId`) or a scripted physical (`actPhysScript`): an ITEM used by seat 0 was drawn with the swing's run-up.

Measured on the rule's cartridge, playthrough leg 92 (Flea's fight; seat 0 uses item BE -- the port's trace
`pc-act-item .. itemId=190` on its tick 6983 -- and `$A013` is 01 from row f42523):

    `$9907` (seat 0)   C6 on row f42510, 2C on f42546, 6C on f42561 -- the same rows in the port's WRAM
    picture f42600     the cartridge: the pose of 6C, the arm raised, facing the screen; the port: his back, the
                       run-up -- 398 px, x 112-127 / y 126-159

With `actItemId` in the same test the stance pass draws the published pose: leg 92 f42600, leg 82 f23100 (406 px)
and leg 67 f18900 (398 px) are 0 px. Check `field-picture-an-item-is-not-the-swing-vs-cartridge` (leg 82).

(The baked ladder itself -- seat 0 only, whoever sits there -- is the port's own shortcut for the unscripted
physical; not looked at here.)

## 10. 2026-11-14: a sprite of OBJ priority 0 seen through the BG (Masa & Mune's tornado)

Mode 1's order (BGMODE 09) is BG3.1 > OBJ3 > BG1.1 > BG2.1 > OBJ2 > BG1.0 > BG2.0 > OBJ1 > BG3.0 > OBJ0. A fight's
cells carry `$99B5 + cmb` as their OAM priority (CF/EB1E; CC/E3F9's default is the fight's `$A5E3`, 2 or 3). Three
things write it afterwards: the anim-script's ops D9 / DA and a background program's op 0F -- CD/2B5C `LDX $CD00 /
STZ $99B5,X` -- which puts a combatant at priority 0, under BG1 and BG2 at either priority.

Measured on the rule's cartridge, playthrough leg 67 (Denadoro's cave, Masa & Mune combined, the tornado):

    the arena's lines   TM 13, TS 10, CGWSEL 02, CGADSUB 07 (`--hdma` from the state of f32399: math on BG1 BG2 BG3,
                        add, no half; `$BE8D` 13 10 17 17 and `$BE95` 02 07 on both sides, f32300-f32390)
    `$99BB`             00 on row f32379 (CD:2B63), both sides
    OAM 16-27           the enemy's twelve entries: attribute 38 on f32380, 08 on f32400
    pictures            f32380 and f32381 the enemy opaque; f32382 on, added to the cave's pixels (white 30 30 30 over
                        the rock reads 31 28 27, 27 28 27 ..)

So with OBJ on both screens and the sub screen added to the BGs, a cell under a BG pixel is that pixel's SUB pixel:
main BG + OBJ. The port had the mechanism for the BG priority-1 pixels only (field.c g_objSubMask, set from the
bake's levels: the field's sprites settle the lower levels with a stencil); in a fight every level that beats the
cell is in the mask now -- 1474-2066 px on each picture of f32382-f32420 -> 0.

And the switch's frame: the row is f32379 and the picture f32382, a pose's distance (sec. 2). Both writers come after
the compose in the cartridge's frame -- the runner CD/1609 later in the same service, the script in the main loop --
so the mirror of a frame holds the priority the frame before left. The port's compose comes after its runner: the
mirror's copy of `$99B5..$99BF` is the tick's first state now (battle_nmi.c battleOamPrioBefore). Before, the form began
a picture early (f32381: 2044 px).

Checks `field-picture-low-priority-sprite-is-the-sub-pixel-vs-cartridge` (f32401) and
`field-picture-low-priority-reaches-the-mirror-a-frame-later-vs-cartridge` (f32381).

Not looked at: a cell of priority 0 / 1 under a BG pixel that has NO math, or with OBJ off the sub screen -- the
cartridge hides it; the port still draws it on top. No measured picture has one.

## 11. 2026-11-14: OBJ on the sub screen alone -- the tile still wins; and whose pixel a pixel is

Playthrough leg 43 is a fight in Arris Dome's info centre, a room seen through BG3 (the 2300 A.D. rooms' dust): the
arena's blocks read `$BE8D` 04 13 and `$BE95` 02 44 -- TM BG3 alone, TS BG1 BG2 OBJ, the sub screen added to BG3 and
halved. Every sprite is a sub pixel there (field.c g_objSubMask = 4), and the port's foreground pass, which paints a
BG1 / BG2 priority tile back over a sprite of priority 2 or less, skipped every pixel a sprite had been mixed into.
That is right with OBJ on BOTH screens (sec. 10: the tile is the main screen's and the sprite shows through it). With
OBJ on the sub screen ALONE the tile is on the sub screen with the sprite and beats it there as anywhere: the sub pixel
is the tile's, and the picture is the arena's without the sprite.

Measured on the rule's cartridge:

    f600    Marle fallen: `$9909` 4E, OAM 4-7 at (193,159) (145,159) (177,159) (161,159), attribute 2E (priority 2);
            BG1's tilemap words at her place read 2D01 / 2D10 / 2E85 (bit 13: priority 1; VRAM at the records'
            scroll); she is not on the picture
    f620    `$9909` D9, OAM 4-7 at (179,143) (163,143) (163,175) (163,159); what the port showed and the cartridge
            does not is all below y 153 (x 163-178, y 153-174)
    the port  showed her whole: 391 px on f600, 231 on f620, 231-608 px on each picture of f560-f640

The pass asks g_objSubBoth now. f540-f700, every second picture: 0 px.

And six pixels: on f654-f664 a rising number (OBJ priority 3, in front of the tile) crosses her cells. The priority
mask the pass reads was marked by comparing the picture before and after each combatant -- the pixels it CHANGED --
so the number's white pixels that fell on white pixels of her cells kept her priority 2 and went under the tile
(x 169-171, y 164-166). plot() stamps the mask where it draws.

Checks `field-picture-sub-screen-priority-tile-covers-the-fallen-vs-cartridge` (f600) and
`field-picture-a-number-over-a-covered-pc-keeps-its-pixels-vs-cartridge` (f660).

## 12. 2026-11-14: sec. 6 corrected -- the held seat is the old TILES at the new record's cell offsets

Sec. 6 held the whole pose a seat's tiles still are. The builder C1/1C4A does two things at the build: the record's
tiles into the seat's buffer (VRAM later, or never) and the record's dx,dy into `$9F47..`, which the compose reads on
the next frame. So an un-uploaded pose is on the screen as the OLD tiles at the NEW record's offsets. Sec. 6's case
(Magus, 5C held under 00) drew the same either way; the victory of leg 43 does not:

    Marle's `$9909`    62 on row f1403, 63 on f1407 (the ladder's 64th call); `$E5` / `$A4` 00 to the leg's end
    VRAM $0281-$03FE   changes between f1404 and f1406; the same on f1407, f1408, f1410, f1420, f1500
    OAM 4-7 on f1800   (186,136) (170,132) (168,162) (169,148)
    the port           the 62 whole: 279 px of her (the audit's sample went from 85 px to 343 with 5372dbb)

fight_members.c ctAnimengPcBlitOn takes the tiles' record and the offsets' record apart. Check
`field-picture-held-tiles-stand-on-the-new-cells-vs-cartridge` (f1800); sec. 6's own check stands.

## A script's hop is a main-loop value (2026-11-15)

`$A4AF,X` has two writers. The slide's hop is the service's (CF/F158-F18B, in the stepper before the compose): row r on
picture r + 2, like a foot. Ops C4 / C5 are the script's: C1/6F9A reads two operands (the goal `$80`, the step `$81`;
C5 = C1/6FEF with the goal 0) and, a track below 4, `LDX $A014,X / LDA $A4AF,X / CMP $80 / BEQ ->advance / CLC / ADC
$81 / STA $A4AF,X` (C1/6FBF-6FC9; track 4 walks the list `$A018,Y` the same way, C1/6FCE-6FE1). The main loop runs after
the frame's compose, so the mirror has the step a frame later: row r on picture r + 3, like a pose.

MEASURED on the rule's cartridge, playthrough leg 29 (the enemy's action `$9877` 36, its hop in place): `$A4B2` F0 E8 E4
E2 E1 E2 E4 E8 F0 00 by C1:6FCC on rows f3732, 34, 36, 38, 40, 43, 45, 47, 49, 51 -- the same rows in the port -- and the
pictures differ from the port's on exactly row + 2 (f3734 .. f3753), the cartridge still showing the offset before.
battle.c: the op notes the offset the frame's service left (battleOamHopBefore) and battleOamPosesKeep puts it back
into the compose's copy, as for a script's teleport of a foot. Check
field-picture-script-hop-reaches-the-mirror-a-frame-later-vs-cartridge.

## The status icons' gate is the frame before's (2026-11-17)

The compose's per-combatant entry (CF/E8D4) tests the action gate before the status icons: CF/EDB8-EDC0 `LDA $A013 / BNE skip /
LDA $A0FE / BNE skip / JMP CF/EE2C`. The compose runs before the frame's main loop, so the main loop's C1:40A9 `INC $A013` (an
action's open) on row r is in the compose of the frame after and the icons leave picture r + 3 -- a pose's distance (sec. 1).
MEASURED on the rule's cartridge, playthrough leg 92 (the Flea fight): `$A013` 00 -> 01 on row f80398 on both sides; the icons
(Frog's poison bubbles, Marle's star, Crono's face) are on the cartridge's picture f80400 and gone from f80401. The port's icon
renderer (fight_members.c battleStatusIconRender) reads the compose's copy, which took the frame's own `$A013`: the icons left a picture
early (181 px). battle.c keeps `$A013` / `$A0FE` at the tick's head with the priority row (battleOamPrioBefore) and puts them into
the compose's copy; f80400 0 px. (battleIconBuildFrame, the icon cursor's step, still reads the live bytes: its counters match
the cartridge's WRAM.) Found by the picture-audit triage workflow.

## A hidden combatant loses its cells only (2026-11-17)

The compose's per-combatant entry CF/E8D4 runs CF/EDB8 (the effect objects marked 80, in front), CF/EAC5 (the cells) and CF/EDF7
(the objects marked 40, behind). The hidden flag (`$9FF7,X`, op 29) is read by CF/EAD7 `LDA $9FEB,X / BEQ / RTS` (X = cmb + $0C)
inside the cells' routine, and by the shadow (CF/EA8F) and the afterimage (CF/E9CB) -- not by the two objects' passes (the ROM's
every `LDA $9FEB,X` / `$9FF7,X` in bank CF; the CF/FE28 read is the removal routine's palette part). MEASURED, playthrough leg 127:
op 29 hides the Golem Boss (`$9FFA` = 01 from f17159) and its attached object 0 (`$A3DF..E2` = 00 00 00 80, `$A1D8` = 01) draws
the smoke cloud (tiles 0C2/0C4/0E2/0E4, then 0C6/0C8/0E6/0E8) through f17173; the port skipped the hidden combatant's whole entry
(817 / 451 px at f17165 / f17171). fight_figures.c battleCombatantsRender keeps the objects' passes for a hidden combatant now. Check
field-picture-hidden-boss-keeps-its-smoke-vs-cartridge.

## The boot shows the field's last OAM upload, drawn from it (2026-11-18)

The boot's NMI uploads no OAM (`$7E` = 0, CD/09F1) and the compose's first store of the battle's mirror is the band's seed
(CF:EB60), so through the boot the PPU keeps the OAM, the OBJ tiles and the OBJ palettes the field's NMI last shipped. The port
drew the boot by redrawing the combatants at their staged places with their staged poses, in the field's order and priority
(battleFieldOamOrder, battleCmbObjPrio) -- right while the staged pose is the field's, wrong where the fight's first pose is
not. MEASURED on the rule's cartridge, playthrough leg 35 (the Dragon Tank's fight): f1711-f1727 keep the field's picture of
the tank's head (obj 14) and the Grinder wheel (obj 15), the first battle picture is f1728; the port showed their first fight
poses through the boot (631 px a picture, both sprite drawers). With the field drawn from OAM the entry keeps the mirror, the
VRAM image and CGRAM at C0/0918's save (after the queue's flush) and the boot's pictures draw them through fieldOamDraw, each
entry's OBJ priority stamped for the fight's own foreground pass. Leg 35 f1720 0 px at every offset; the boots already exact
(legs 74, 61) stay so. (Since 2026-12-23 the entries are the fight's pieces, `fightBootFigures`, on the wide picture too.) Check field-picture-boot-shows-the-fields-last-oam-vs-cartridge.

## The compose's copy: the main loop's bytes are the frame before's (2026-12-18)

The OAM builder's check (battle_oam_build.md sec. 5) found three more byte families the compose CF/E778 reads before the
main loop rewrites them, which the port's copy (battleOamCompose, after its whole tick) took live: the effect objects'
animation bytes (CC/F278 at C1/40B9 and the script's ops: `$A1B0`, `$A1D8`, `$A2C0`, `$A260/$A270`, `$AB5F`, `$A3DF`),
ShowDamage's (`$A3D1`, `$A3D4`, the rows `$922D-$92E7`) and the cells' palette field `$993C` (the flash ops 69 / 6A, the
program's op C9 CD/1B82, the death CF/FE59). The painter already drew them a frame behind (h->fxObjCmp, h->objPalCmp, the
popups kept from ahead of the step); the copy now does too: battleAscTick latches the first two families between the IRQ
chain's work and the main loop's (battleOamMainLoopHead), battleOamPrioBefore keeps `$993C` at the tick head. MEASURED on the
rule's cartridge (tools/battle_oam_cmp.py): `$A2C0` 01 by CC:F358 at f1372 is on the OAM of f1374 (marle-heal), `$A3D1` 0 by
C1:5CEC at f581 and the row still on the OAM of f582. No picture moved (tools/port_ab.py, the attract: 5746 pictures, 0 differ).

## Magus fells the party: a lag read as a palette step (2026-12-23)

After Magus felled the whole party the red statue's glow and the torches seemed to run a frame ahead of the cartridge (152-342 px, more
on the frames other cells stepped). The drawing is right: the comparison kept the fight's lag past the fight.

MEASURED, the rule's cartridge against the port, `magus_fight_before.state`, no pad, `300:5E30=01`:

* `$2A1F` = E0: the loss is scripted (bit 5) and the exit has no SPC poll (bit 6). CD/043E runs on f987 on both sides, C0/0283 on f1000.
* What moves the glow is the field's palette records, `$0520-$05AF` (FD/E39C, one step a C0/00DE). The records' `$0520-$059F` and the
  colours `$2000-$21FF` are the cartridge's on every row f970-f1019; so are `$0158` and `$0400`.
* The pictures: the cartridge's f890-f1000 are the port's a frame earlier (the fight), f1001-f1200 the port's two frames earlier (the
  field), 0 px on all 311. The field before the fight is at two as well, and so is the field after GATO's fight won.

So the port shows a fight's last state a frame less than the cartridge, at every exit, and no picture is lost. That is sec. 3's choice:
"the field's stays P + 2".
f880-f889 are not the hand-back's: the last to fall shows the new pose over the old tiles, the seats' upload CF/E510 (PR 460). With it they
are 0 px too.
Check: `battle-picture-seq-party-falls-return-vs-cartridge`.

## Source notes (moved out of the source, 2026-12-10)

Comment blocks that stood in `src/core/battle/battle_effects.c`; the code keeps the ROM reference and points here. Each block is as it
stood (the "port left / drew" sentences are the history of the fix the block documented).

* **A preset is on the screen a frame after its install (gPresetOld, battlePresetKeepOld).**

  ```
  A preset is on the screen a frame after its install: D1/FE4C is the V-IRQ's, at the bottom of the picture
  (battleIrqFrame). Both of its arms -- a pending `$CA24` (the band animator's, a system box's) and the layout's other
  side, `LDA $CA21 / CMP $CA22 / BEQ` (the windows moved by the player's Y or by the target hand, C1/1A53): measured,
  `$CA22` of row r and the strip on the other side from picture r + 2, one picture after the mosaic of the same row.
  The picture of the install's own frame is drawn from the nine tables and the `$CA22` the install replaced:
  battlePresetKeepOld saves them, and CtBattlePictureTables swaps them into the page and into that frame's line-cut
  copies around the compose (the tick's entry swaps back whatever a compose left).
  ```

## Host drawing notes (moved out of the source, 2026-12-10)

Comment blocks that stood in `src/render/battle_draw.c`, verbatim; the code keeps the ROM reference and points here.

* **`g_bOamHost` / `g_bStripShown`**

  ```
  The fight's sprites and strip as the NMI uploaded them (disasm/notes/battle_picture_lags.md): what a frame computes
  for them is on the screen a frame later -- the OAM mirror the frame service's compose built (battle.c
  CtBattleOamShown) and the strip's posted image (CF/E334-E3C0: g_bStripShown, the image as the frame before left it,
  copied before the frame's tick on CD/088D's gates) -- while the registers HDMA feeds from the shadows the service
  writes on line 64 (the mosaic, the bands, the effect layer's) are read in the frame itself.
  ```

* **`ctAnimengPcRecOf` / the PC pose blit and its `lay` record**

  ```
  Blit a PC pose (4 cells) at the live foot, dispatched on charId (the palette is the caller's `palw`). idx = an E3
  assembly index (idle cycle or attack ladder); the 4 cells' top-left tiles are vt0 + {0,2,4,6}. The record and tiles
  come from the sparse bakes first, then from the ROM (battle_facing_engine.md sec. 3.1: the bakes hold the ROM's
  bytes; the ROM path serves the per-facing poses the bakes do not hold). Nothing is drawn only if both are absent.
  (`lay`: the record whose cell OFFSETS the four entries take, when it is not the tiles' own -- a seat whose VRAM still
   holds the pose before: the builder C1/1C4A stores the new record's dx,dy at once (`$9F47..`, what the compose reads
   on the next frame) and its tiles only into the seat's buffer, which the NMI's group upload ships later or, after the
   ladder's last pass, not at all. MEASURED on the rule's cartridge, playthrough leg 43's victory: Marle's `$9909` is 62
   on row f1403 and 63 on f1407, the ladder's last pass; VRAM words $0281-$03FE change between f1404 and f1406 and not
   again to f1500; her four OAM entries stand where record 63 puts them, with the tiles of 62.)
  ```

* **A number's place in the OAM order (`g_bNoPopups`)**

  ```
  One number is one combatant's (the pool's slot is the combatant, battle.h): the compose lays its row at the head of
  that combatant's entry -- CF/E8D4 `JSR CF/EDB8`, which with `$A3D1` set is `JMP CF/EE9F`: `LDA $A3D4,X / BEQ none`,
  the size bits `$92DD,X` and the four OAM entries of `$922D + 16 * cmb`, ahead of the entry's cells (CF/E8F1). So a
  number is in front of its own combatant and BEHIND every combatant the sorted list has before it (the ones nearer
  the screen). MEASURED on the rule's cartridge, the fair's recipe, Crono's first hit on GATO (A mashed): the OAM at
  f448 is Crono's cells 4-7, Marle's 8-11, the number's row 12-15 (`1` `7`: tiles 191 / 197, attribute 31), GATO's
  16-27 -- Crono, standing in front of GATO, covers the number (pictures f448-f456). The port drew every number over
  every combatant. battleCombatantsRender calls this from its walk, one slot at a time.
  ```

* **`battleCombatantsRender`, a hidden combatant**

  ```
  A HIDDEN combatant (`$9FF7,X`, op 29) loses its CELLS only: the compose's entry CF/E8D4 runs CF/EDB8 (the effect
  objects in front), CF/EAC5 (the cells, whose CF/EAD7 `LDA $9FEB,X / BEQ / RTS` with X = cmb + $0C is the only
  hidden gate of the three) and CF/EDF7 (the objects behind); the shadow (CF/EA8F) and the afterimage (CF/E9CB) read it
  too. MEASURED on the rule's cartridge, playthrough leg 127 (the Golem Boss's exit from the wing): op 29 hides the
  boss (`$9FFA` = 01 from f17159) and its attached object 0 (`$A3DF..E2` = 00 00 00 80, `$A1D8` = 01) draws its smoke
  cloud through f17173 (817 / 451 px the port lacked, which skipped the hidden combatant's whole entry). (The CF/FE28
  read the old comment cited is the removal routine's palette part, not the compose.)
  ```

* **An orbit's depth is the mover's on its own picture** (comment in `src/core/battle/battle.c`, mover mode 5's matrix byte). The
  compose that follows in the same IRQ chain reads the byte as the mover just left it, like the point it moves (the
  tick's head latched the matrix before the movers). MEASURED on the rule's cartridge, playthrough leg 150
  f27599-f27600 (two flames round Magus, objects 0 and 1): object 1's first step writes `$A3EB` = 41 and its OAM entry
  is behind Magus's cells on that picture (entry 13 at (111,63), after his 8-11; the picture before had it in front,
  entry 8 at (111,71)); the port drew it in front for one more picture (13 px).

Detail that stood as comments in `src/core/battle/battle.c`, verbatim; the code keeps the ROM reference and points here.

* **op 2B (C1/588D) zeroes the offsets a picture late** (`src/core/battle/battle.c`):

  ```
  C1/588D `STZ $A4A4,X / STZ $A4AF,X` (the list's twin C1/5895-58A0 on track 4): the main loop's stores, after
  the frame's compose (CF/E778, the NMI's service), so the zeros are on the picture a frame later -- held for
  the compose like ops C4 / C5's step. MEASURED on the rule's cartridge, playthrough leg 92 (the Flea's
  orbit, mode 3, around Frog): the orbit service CF/F211 / CF/F21D writes `$A4AF` / `$A4A4` 0C / 1D (Frog)
  and F3 / E2 (the Flea) on row f85773 and op 2B zeroes them on row f85774 (C1:5893); the cartridge's OAM
  keeps the f85773 offsets on pictures f85774 AND f85775 and has both at the centre on f85776. The port's
  compose took the zeros on f85774: both a picture early (1784 px).
  ```

* **a script's teleport of an effect object and the links** (`src/core/battle/battle.c`):

  ```
  A script's teleport of an effect object (C1/5652-5664) is the main loop's, after this frame's IRQ chain: the links
  (CF/ECC2) copied the object's point as it stood BEFORE the teleport, so an object linked to it through bit 6 (CF/ECEF-
  ED0E) keeps that point until the next frame's links -- in the compose and in WRAM. MEASURED on the rule's cartridge,
  playthrough leg 143 (the Goon's Hurricane, f51224): `$A242 = 8F by CF/ECFF`, `$A252 = B0 by CF/ED0B`, then `$A240 =
  90 by C1/565C`, `$A250 = B1 by C1/5664`; object 1's strand is drawn at 8F/B0 on f51225's picture and takes 90 on
  f51225's links. The port's links run after its track loop, so they saw the teleport.
  ```

Detail that stood as comments in `src/core/battle/battle.c`; the code keeps the ROM reference and points here.

* **The exit tail's scroll registers come before the drift (D1/F4F5-F545).** D1/F4F5-F545: the six scroll registers
  take `$2C70..$2C7B` themselves -- no records any more -- with long stores, and BEFORE D1/F549's drift: the picture
  shows the counters as the last NMI left them, the fight's phase between the palette and the scroll kept into the
  tail (CtBattleArenaFillWords: these words). MEASURED on the rule's cartridge, playthrough leg 157 (both exits, f8920
  on / f21247 on): the palette steps alone on f8930 / f21249 / f21257 and the scroll on the frame after; the port drew
  the tail from the drifted counters, a step ahead, and never made those pictures (31295 px each).
* **CD/048F's shadow stage comes after its frame's NMI (`battleFxTeardownStep`).** CD/048F JSR CD/0CF6, after
  CD/048C's `JSR CD/3E75` -- a wait, so the NMI that copies the staging into the live records (D1/E7AF) is the next
  frame's. A step run ahead of this tick's NMI head stages after it. MEASURED on the rule's cartridge, playthrough leg
  159 (f64125, the Core): `$BE91 = 02 01 by CD/0D0E` with `$BE8D` still 11 00, then `$BE8D = 13 02 by D1/E7B5` on
  f64126; the port turned BG2 on a frame before the palette record blacked it (33912 px, the scene un-faded for one
  picture).
* **CD/0497-04A1, the teardown's tail, comes after its frame's NMI (`battleFxTeardownStep`).** CD/0497-04A1 follow
  CD/0492-0494's wait (`JSR CD/3E75`), so on the main loop's CD/0453 they run after that frame's NMI: its CF/E3C0
  uploads the page before CD/0E23 puts colours 24-31 back, and its CD/1609 still sees `$CCEA`. MEASURED on the rule's
  cartridge, playthrough leg 57 (the inn's fight, from the state cut on f2272): on f2275 CD/088D -> CF/E3C3 (the
  upload), FD/E39C -> FD/E624's last copy, then `$2234 = 44 by CD/0E2E`; the port's step ran CD/0E23 ahead of its NMI
  head and showed colours 26-27's restored values a picture early (455 px of the room's light).
* **The menu pass inside CD/039E's fifteen waits (the exit, `battleFleeStageTick`).** CD/039E is the post and `LDA #0F
  / JMP CD/3E3B`: its fifteen waits are CD/3E75's, each the NMI and then `JSL C1/0012` = C1/10E3 -- the menu pass on
  the request the frame service goes on raising every fourth frame. CF/FBE5's waits before it (CF/FCFB) and CD/0516's
  after it (CD/3E7D) have none. MEASURED on the rule's cartridge, playthrough leg 65's fight ending at f68168 (CF/FCE9
  `JSL CD/0006` on that frame, `--cputrace`): `$993A` 01 on row f68163 and 02 on f68167 (CF:E748, under CF/FBE5's
  waits), 00 on f68169 (C1:10EB, the first of the fifteen: a whole pass) and on every row to f68186 -- the requests of
  f68171 / 75 / 79 / 83 consumed on their own frames -- then 01 on f68187, 02, 03, 04 on f68199 (CD/0516's waits and
  the close). The port made no pass in the exit: 01 .. 0A, one every fourth frame.
* **The OAM mirror as composed and as uploaded (above `gOamCmpHost`).** The combatants' OAM, as the compose built it
  and as the NMI uploaded it (disasm/notes/battle_picture_lags.md). The frame service runs the walk stepper, then the
  part link, then the compose (CF/E748 `JSR CF/EFAF`, CF/E761 `JSR CF/F9D3`, CF/E778 `JSR CF/E83A` behind `$A028`),
  before the frame's main-loop iteration: the OAM mirror $0700 it fills holds the feet the stepper has just moved and
  everything else -- the cells, the poses, the offsets -- as the main loop of the frame BEFORE left it. The NMI at the
  head of the next frame ships the mirror (CF/E300-E330, behind CD/088D's gates). So a foot the stepper moves in frame
  F is on the screen in F + 1, and a pose the main loop sets in frame F in F + 2 (measured, the forest's Hetakes: a
  foot of row r in picture r + 2, a cell in r + 3). The port draws the combatants from their records, not from a
  mirror, so the mirror is the fight's state at the compose: the host and its WRAM page copied there
  (battleOamCompose) and that copy handed over at the next NMI head (battleOamUpload). CtBattleOamShown gives the
  picture the uploaded copy -- with the host's own "as uploaded" members (the palette rows, the dither level, the
  effect objects, the hand, the bracket, the cloud, CGRAM, the strip) taken from the live host, where the NMI head has
  already put this frame's. The afterimage's entries stay the copy's: the trail is drawn with the body it trails (the
  attract's Ice Sword: three whole frames 0 px with the copy's, 1100-1500 px with the live latch).
* **The hidden flags `$9FF7,X` in the mirror (above `gOamGateHid`).** ...and the hidden flags `$9FF7,X` the compose
  reads (CF/EAD7 `LDA $9FEB,X`, the shadow's CF/EA8F, the afterimage's CF/E9CB; X = cmb + $0C). Their writers all come
  after the compose in the cartridge's frame: a script's ops 29 / 2A / 5E / 5D (C1/5844, C1/5879, C1/5D12, C1/5CF1,
  the main loop) and the background program's op 80 1B (CD/2A8B `INC $9FFA..$A001`, the run-off's enemy hide), which
  the runner CD/1609 makes after the NMI's line-64 wait CD/09AA -- the compose is CD/0997's `JSL C1/000C`, ahead of
  both. So the mirror of a frame holds the flags the frame before left. MEASURED on the rule's cartridge, playthrough
  leg 107 (loc 0EC's run-off): `--hookpc CD2A8B` visits on f14760 at line 64 and `--hookpc CFE83A` at line 225 of
  every frame; the three hidden enemies' cells (OAM 4-27) are in the cartridge's OAM to f14761 and gone on f14762. The
  port took the flag at its compose after the runner: the cells off a picture early (62 px in front of Crono on
  f14761). Leg 34 (a script's op 29, `$9FFB` 01 on row f15961, the enemy still on the cartridge's picture f15963) is
  the same law from the main loop's side.
* **A script's op C4 / C5 offset `$A4AF` in the mirror (`battleOamPosesKeep`).** ...and the offset `$A4AF` a script's
  op C4 / C5 steps (C1/6F9A: `LDA $A4AF,X / CMP $80 / BEQ / CLC / ADC $81 / STA $A4AF,X`, C1/6FC9 and its target-list
  twin C1/6FE1): the main loop's too, where a slide's hop is the service's (CF/F158-F18B) and stays the frame's.
  MEASURED on the rule's cartridge, playthrough leg 29 (the enemy's action `$9877` 36, its hop in place): `$A4B2` F0
  E8 E4 E2 E1 E2 E4 E8 F0 00 by C1:6FCC on rows f3732-f3751, the same rows in the port, each step on the cartridge's
  picture row + 3 like a pose; the port's mirror took the step on its own frame, a picture early (294-676 px on the
  step's picture, ten of them a hop).
* **The compose's `$A028` gate (`h->composeHeld`).** The OAM compose (CF/E8AF) runs in the V-IRQ chain that the NMI
  interrupts, at vPos 13 of the frame after the IRQ, so it reads $993C as the previous main loop's script left it and
  the next NMI uploads what it wrote (the picture shows a script's change two frames later). The compose is gated on
  $A028 (CF/E764 `LDA $A028 / BNE ->E77B` over CF/E775 `DEC $A012` and CF/E778 `JSR CF/E83A`): it runs in CD/0997's
  `JSL C1/000C` -> CF/E58A, ahead of the runner and CD/09B2's `$A028 := $CD29`, so it reads the value the previous
  frame left. While it is set (program op DE 01) nothing of the compose runs and the OAM shadow keeps what the last
  one wrote.
* **The presence bytes `$96F5 + cmb` in the mirror (`h->presCmp`).** ...and the presence bytes it gates each combatant
  on (CF/E845 `LDA $96E9,Y / BEQ`, Y = $0C + cmb: $96F5 + cmb). A combatant the main loop makes present is in the list
  of the next frame's compose and on the picture after its upload. MEASURED on the rule's cartridge, playthrough leg
  114 (Giga Gaia's hands back): `$96F5` 7 / 9 rise on f63095 (the `--peek` series), their cells 80-8E / A0-AE are at y
  240 in OAM to f63096 and at their feet from f63097; the port drew the hands as the byte rose (3116 px on f63096).

Detail that stood as comments in `src/core/battle/battle_move.c`; the code keeps the ROM reference and points here.

* **The NMI's stepper, the parts' link and the main loop's foot writes (`src/core/battle/battle_move.c`, above
  `battleNmiFootMarked`).** CF/EFAF + CF/F978, the NMI's stepper: `LDA $A013 / BNE / LDA $A0FD / BEQ -> JMP CF/F978`,
  then per slot `LDA $98A7,X / BEQ next / DEC $9819,X / BNE next / reload from $9742,X / phase += $98C2,X` and the
  foot from the base. It reads the segment's flag and nothing else: no presence, no mode, no Wait submenu ($99E0 is
  C1/3714's), and it is not behind the main loop's CD/0009 -- an action's close tail and the effect teardown leave the
  walkers stepping (a return segment in flight steps on the frame after `$A013 = 0`, while C1/3714's counter $9897 is
  still frozen). CF/F9D3, the parts' link (the NMI chain's CF/E75C `LDA $AA63 / BEQ / JSR CF/F9D3`, every frame, after
  the stepper and the action's movers): `LDA $A002 / TAY`, then for X = 7..0 with `$96F8,X` set: `$1D0F,X = $1D0F,Y +
  $AA64,X`, `$1D26,X = $1D26,Y + $AA6C,X` -- a multi-part boss's pieces (e.g. Zombor's halves) stand where the master
  stands, plus their staged offsets. THE MAIN LOOP'S FOOT WRITES AGAINST THE NMI CHAIN. A frame is its NMI chain --
  CF/E748 `JSR CF/EFAF` (the movers), CF/E753 `JSR CF/ECC2` (the effect objects' links), CF/E761 `JSR CF/F9D3` (the
  parts' link), CF/E778 `JSR CF/E83A` (the compose) -- and then the main loop's iteration, whose script is the only
  main-loop writer of a foot inside an action: C1/5631- 564A (ops 19 / 1A / 1B, the teleport) and C1/6D43-6D4C /
  C1/6DEF-6DF8 (ops C0-C3 on a combatant, the orbit arm). So every consumer in the chain reads such a foot as it stood
  BEFORE the write and takes the new one on the next frame's pass. The port runs the script ahead of its links and its
  compose, so each script store marks the combatant (battleAscFootMark: gOamPosScript, the foot of before in gOamPreX
  / gOamPreY) and the chain's consumers read through battleNmiFootX / battleNmiFootY.

* **A fight's tile step, held a frame (`src/app/field.c`, `g_bTileQ` / fieldTileDmaFlush).** The battle's IRQ makes these
  DMAs on line 211, under its forced blank: they are on the screen in the NEXT frame, like everything else a fight
  uploads. The DMAs are kept as issued (the bytes of that frame) and reach the port's VRAM image and the scene's
  characters at the head of the next battle frame. Holding only the re-bake did not do: a frame that re-bakes the
  arena for another reason -- a CGRAM step of a fade -- drew the stepped tiles at once. Measured on the rule's
  cartridge, GATO's song (gato_wait): the fair's pennants step on the frames the song's records fade the page, and
  each such step was a picture early (f1050, f1058, f1066, f1082 ..: 399-441 px).

* **The CGRAM page of a fight's entry frames** (`src/app/field.c`). ...and the frames of a fight's entry before the
  module's own NMI is installed (battle_nmi.c battleFightNmiOn: the frame op D8 ran in, C0/1895-18A4's, C1/0000's first)
  end in that same NMI, C0/EA63 -> EB86 `JSR C0/712E`: the page as each frame's main thread left it -- a colour
  record's step (FD/E39C: the main loop's C0/00CD, and C0/00E6 inside the entry's C0/189D `JSR C0/00DE`) is on the
  screen from the frame after its store. The frame op D8 ran in is still a field picture (this frame's page, like any
  field frame's); the two after it are drawn a frame nearer the cartridge's (a fight's pictures are), so they take the
  page the NMI BEFORE this frame shipped. MEASURED on the rule's cartridge. Playthrough leg 137 (Death Peak; op D8 on
  f20897, C0/189D's build on f20898): FD:E563 turns `$2254-$225D` on f20897 and c20898 shows them; the port's boot
  kept the copy of the frame before for one more picture (168 px of the snow's cycling colours). Leg 125 (the
  Blackbird, loc 170; C0/189D's build on f90636: `$0153` 01 -> 00, `$0158` 14 -> 15): `$229A` 386A -> 7C1F on f90636
  itself, c90636 still shows 386A and c90637 the new colour (27 px with this frame's page on both pictures).
* **The tile step of the frame a fight is called in** (`src/app/field.c`). ...and the frame the fight is called in (the
  module's tick 0: op D8 ran in this frame's VM pass) is the field's whole: its main loop's C0/00C7 flip, its NMI and
  its IRQ. MEASURED, the rule's cartridge, playthrough leg 95 (loc 1BF, the transfer at f641): `$0153` 01 and `$051D`
  11 -> 12 on f641, 00 and no step on f642. The step's tiles are DMA'd by the IRQ on line 211 and are on the screen in
  the next frame, like everything else a fight uploads (disasm/notes/battle_picture_lags.md): the DMAs of the frame
  before reach the scene now, this frame's are held (fieldTileDmaHoldCb).
