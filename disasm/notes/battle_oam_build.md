# The fight's OAM: what the ROM builds each frame, and what the port lacks

Dossier for the decoupling plan's P3 battle sprite cut (docs/DECOUPLING_PLAN.md). 2026-12-18.

Tags: **[ROM]** = read here with `tools/romdis.py` (file
offsets given); **[NOTE]** = stated in disasm/notes (file + section); **[PORT]** = read in the source (file:line, main
checkout unless "branch" = the P3 frame branch (PR #324 and the windows cuts stacked on it)); **HYPOTHESIS** = not derived, to measure.

## 1. The ROM's fight OAM, per frame

### 1.1 Where it lives and who ships it

* Mirror: `$7E:0700-$08FF` (128 x 4 bytes: X, Y, name, attribute) + high table `$0900-$091F` (2 bits an entry: X bit 8,
  size). **[ROM]** CF/E300-E330 (`0FE300`): DMA channel 7, `$4370` = 00, `$4371` = 04 (-> `$2104`), source `$00:0700`,
  size `$0220`, `$2102` = 0, `$420B` = 80. Reached from the battle NMI: CD/08B4 `JSL C1/0009` -> C1/0009 `JML CF/E300`
  (**[ROM]** `010009`; gates `$CE0F`, `$CD02`: **[NOTE]** battle_hud_upload_pipeline.md sec. 1.1-1.2).
* The park, every NMI: **[ROM]** CD/0989-0993 `LDA $CD2D / BNE / LDA $A028 / BNE / JSL CE/F066`. CE/F066 (`0EF066`,
  bytes hand-read: `E2 10 A2 10 A9 F0 9D 0D 07 ... CA CA CA CA D0 9D C2 20 A2 1E A9 AA AA 9D 00 09 CA CA D0 F9 8D 01 09
  ... 6B`): Y = F0 for entries 4-127 (`$0711 + 4k`), and the high table `$0901-$091F` = AA (every entry from 4 on is
  16x16, X bit 8 clear). `$0900` (entries 0-3) is not touched. `$CD2D` = program op E0's "no clear" (port name
  BR_FX_OAM_CLEAR_OFF, src/core/battle/battle_ram.h:761).
* The compose: **[ROM]** CD/0997 `JSL C1/000C` -> `JML CF/E58A` (`01000C`), the frame service: CF/E5A7 the status
  colour cycle CF/E7D7, CF/E6AA-E6D3 entries 0-3's palette bits (`$0703/07/0B/0F & F1 | $9F46`), CF/E748 `JSR CF/EFAF`
  (stepper), CF/E74B-E759 while `$A013`: CF/EC78, CF/ECC2, CF/ED18 (afterimage record), CF/E781 (popup animator),
  CF/E75C `JSR CF/F9D3`, CF/E764 `LDA $A028 / BNE skip` ... CF/E778 `JSR CF/E83A` (`0FE740`).
* Timing: the DMA at NMI N+1 ships the mirror NMI N composed, plus what the main loop wrote between (the cloud CD/2BFC,
  the bracket/hand C1/1115...). **[NOTE]** battle_fx_sprites.md sec. 5 ("compose ... CD/2BFC ... the NMI's OAM DMA
  after both"), battle_picture_lags.md sec. 3/5; the port models it as a state snapshot (sec. 2).

### 1.2 CF/E83A: list + walk (D = `$1D00`; objects `$0C-$16` = combatants 0-10)

**[ROM]** `0FE83F`/`0FE8FA` (romdis desyncs at FE900 with m=0; re-read with m=1) and **[NOTE]** battle_enemy_cells.md
sec. 4, battle_sprite_zorder.md "Host drawing notes":

```
FE83F-E86E  for obj 0C..16: present ($96E9,Y = $96F5+cmb) -> key $1D8A+n = $1D17,Y (foot Y $1D23+cmb), id = obj|40;
            $1D39,obj = $A5C1,obj ($A5CD+cmb, the "front" flag); if set: $1D39 = 01, second entry key FE, id = obj
FE873-E89F  selection sort, descending key (ties keep the lower object first); FE8A1 terminator FF
FE8A6-E8B2  $C5 = $C7 = $C3 = 0; $C9 = 0x0010 (the OAM cursor: entry 4; entries 0-3 are the main loop's)
FE8B4  walk: id bit 7 -> end (FE926: D = 0, RTS)
FE8C2  $39,obj bit 7 (front entry already drew the cells) -> FE906
FE8CB  $73,obj = 0 (no cells: the entry's byte count) -> FE906
FE8D4  JSR CF/EDB8    the entry's FIRST OAM, one of three (mutually exclusive):
         $A3D1 (ShowDamage) -> CF/EE9F: the number row, 4 entries copied from $922D + 16*cmb; $0900[$902D[cursor]] =
                               $92DD,cmb (a whole high-table byte)
         else !$A013 && !$A0FE -> CF/EE2C: the status icon, 1 entry: CC:F6D4[$A4D0 + 4*$A4DB] + foot, attr | $A5E3
                               (frame countdown $A4BA/$A4C5 stepped HERE, inside the compose)
         else CF/EDCD-EDF6: effect objects whose $A3DF[11k + cmb] has bit 7 (k = 0..7), each via CF/EEEB
FE8D7-E8F1  Y = $0700 + $C9; X = CC:F84D[obj*2] = $11B0 + cmb*16 (the name/attr template CC/ED87 built from
            CC:FAF3); $CD = ($73 + 1) >> 4; JSR CF/EB94: copy name+attr of 4 entries per group (a big enemy runs on into
            the next combatants' template entries -- battle_enemy_cells.md sec. 3)
FE8F4  JSR CF/EAC5    the cells: hidden gate CF/EAD7 `LDA $9FEB,X / BEQ / RTS` (X = obj); base = $1D0C/$1D23 + cmb
            + $A498/$A4A3 (signed); attr = $9930|$99A9 (CF/EB1E); count CC:F50A[$9670*2]; per cell X = $9F47 + baseX,
            Y = $9F49 + baseY, $0702 = ($0702 & C1FF) | attr<<8 (name and flips kept), X bit 8 via $902D/$8E2D
            (CF/EB60-EB7C); $C9 += 4 per cell (battle_animeng_builder.md sec. 3)
FE8F7  JSR CF/EDF7    effect objects with $A3DF bit 6 -- only while $A013 && !$A3D1
FE8FA-E904  front entry ($39 = 01): $39 = 80, skip the shadow -> FE909
FE906  JSR CF/EA8A    the ground shadow: $A5CC,obj && !$9FEB,obj -> ONE entry (X $1D00,obj - 8, Y $1D17,obj - 4,
            name 02, attr $A5E3 | $9F46) and the cursor += 0x10: it CONSUMES 4 SLOTS (the other 3 keep the park's F0)
FE909-E91E  $A013 && id bit 6 && $A186,obj -> JSR CF/E92C: the afterimage, 4 more copies of the cells (CF/E99C ->
            CF/EB94; OAM writes CF/EA4E-EA72), newest first (battle_afterimage.md "The ROM")
FE921  INC $C3 / JMP FE8B4
```

CF/EEEB (effect object o = `$A3DF & 7`): point = `$A240+$A260`, `$A250+$A270`; gate `$A1B0,o`; frame `$A2C0 & 3F`,
cell count `$A05B[f]`, cells at `$7E:4500 + CC:F7C0[f*2]`; per cell X/Y = cell + point, name = `$4502`, attr =
`($4503 & CF) | $AB5F,o` (CF/EF66-EF6D), X bit 8 / off-screen rule CF/EF70-EF8A; cells walked FORWARD (cell 0 =
lowest OAM). **[ROM]** `0FEEEB`.

Order of OAM in one frame (lower index = in front): 0-3 main loop (bracket/hand); from 4, per list entry front-first:
[number row | icon | fx-80 objects] -> cells -> [fx-40 objects] -> shadow (4 slots) -> afterimage copies. A program's
cloud (CD/2BFC, main loop, after the compose) MVPs entries 4.. down by 16 and writes 4-19 (battle_fx_sprites.md
sec. 5), so on those frames the whole compose sits at 20+.

Other `$0700` writers found by byte search (`STA $0700/0701,X|Y`, `STA $0900`): C1/1123-112E, C1/1AC4-1ADA,
C1/114F-1B03 (entries 0-3: battle_bracket.md, battle_multitarget_cursor.md), CC/EEEC and CF/FCC9 (`$0900` = FF:
boot / victory teardown), CE/F0D6 (the park), and the CF/E8xx-EFxx compose stores above. **[ROM]**

## 2. What the port has today

* **No builder of the fight's `$0700` bytes.** Nothing ports CE/F066 or CF/E83A's stores. **[PORT]** grep of src/
  for `0x0700`/`0x0900`/`BR_OAM*`: the only battle writes are CD/2BFC's cloud (`$0710-$074F`, its MVP, `$0901-$0904`:
  src/core/battle/battle_effects.c:2797-2818), `$0900` byte 0 (src/core/battle/battle.c:5157, src/core/battle/battle_victory.c:383), and the number rows'
  staging `$922D` (F0 fill src/core/battle/battle_script.c:2216, rise src/core/battle/battle.c:1911 -- but the drawer reads h->popups, not
  these bytes, src/render/battle_draw.c:1544-1590). (Since sec. 5 item 5 the port lays the digit rows there too.)
* **"The compose" in the port is a STATE snapshot, not OAM** (src/core/battle/battle.c:5322-5420): battleOamCompose copies the whole
  host + 64 KB WRAM (gOamCmpHost/gOamCmpMem) at CF/E778's point, with the gates the ROM reads a frame stale
  (battleOamPrioBefore `$99B5`, `$A013`, `$A0FE`, `$9FF7`; battleOamPosesKeep `$9907`, popups, shadows, teleports, hops);
  battleOamUpload (the NMI head, src/core/battle/battle.c:4590-4620) promotes it to gOamShown; CtBattleOamShown hands the picture
  that copy. The painter then re-derives every piece from it.
* **The nearest thing to an OAM image: the line-limit listing** (src/app/field.c:1302-1345). field_bcompose.c (branch
  ~310-317) runs battleCombatantsRender + cloud + bracket + hand once with g_bCellMode = 1: every blitter calls
  battleObjCellBegin(x, y, size) once per OAM entry, so g_bCell[] is the entries' (x, y, size) in PAINT order (the
  reverse of OAM order). No name, attribute, palette or pixels.
* Per-entry data the port does keep in WRAM, ROM-shaped: `$9F47/$9F49` (C1/1C4A's position pass, src/core/battle/battle_walk.c:83-87),
  the OBJ tile mirror / VRAM image for enemies and effect sheets (g_bObjVram, src/render/battle_draw.c:1106-1196), `$1D0C/$1D23`,
  `$A5CD` (BR_FRONT_ENTRY), `$A3DF`, `$A240..`, `$A2C0`, `$A48E/$A4DB`, `$AB93..`. NOT in WRAM: the `$11B0` template (read
  from CC:FAF3 directly, src/core/battle/battle.c:379-411), `$1D73` (byte counts), `$1D39`, `$1D8A/$1DA1` (the list); the shadow
  flag, popups, effect-object state and afterimage flags live in host structs (h->ascShadow, h->popups, h->fxObjShown,
  h->trailShown).
* Field-only OAM checks exist (CtBuildFieldOAM src/render/oam.c; runCheckOAM src/verify/harness_dumps.c:375-395; the B271 sweep
  src/verify/harness_sweep_battle.c:1871-2004). Battle-side scripts read only entries 0-3 (tools/target_hand_page_cmp.py:84,
  tools/caster_radius_dispatch_cmp.py:123). No check compares the port's fight OAM with the oracle's.
* Could the picture be drawn from what exists? **No**: there are no names/attributes, and the palettes the painter uses
  are not all CGRAM rows (sec. 3).

## 3. battleCombatantsRender, piece by piece (src/render/battle_draw.c:1766-1842)

| Port layer (file:line) | ROM OAM it stands for | Mismatch with an OAM cut |
|---|---|---|
| battleObjOrder / battleFieldOamOrder (269 / 227) | CF/E83F-E8A1 list; boot: the field's saved OAM | already ROM order |
| battleEnemyGenRender (1277), battleEnemyPoseBlitT (1209) | cells, CF/EB94 + CF/EAC5 | colours = E4 record 1-12 (CtBattleEnemyPalRom) + CGRAM tail 13-15 (battleEnemyPalTail 331), flee fade applied in the draw (battleFleeObjPal 336: h->palK), not the shipped CGRAM row |
| battleStanceRender (492), ctAnimengPcBlitOn (879) | PC cells, same routines | tiles from the PC sheets (ctAnimengPcGather), not a VRAM image; row = 5+seat from fxCgram |
| battleFlashPalFor (294) | attr palette 4 (op 69, C1/5E32) | fallback row built from D1:4D90 in the drawer when "no script parsed" -- port-side; equals CGRAM row 4 only if the script ran (HYPOTHESIS otherwise) |
| battleDissolveRender (1411) / battleDissolveBlitCells (1379) | the corpse's cells, unchanged entries | the dither is a VRAM tile edit (CD/010A on the mirror, CD/3ED2 ships; battle_dissolve.md part 1); the port applies it per pixel in the drawer (D[y][x] >= level, packet split) |
| battleStatusIconRender (438; PCs inside battleStanceRender ~600) | CF/EE2C, 1 entry, front of the cells | enemies only in the walk (cmb 3-10); ROM runs it for every combatant |
| battleFxObjRender (1636) via battleFxDrawOam (1595) | CF/EDB8 / CF/EDF7 -> CF/EEEB | closest to OAM already: builds (x, y, name, attr) per cell from `$4500` and draws from fxObjChr + fxCgram |
| battleFxPopupEntry / battleFxPopupRender (1740 / 1544) | CF/EE9F, 4 entries from `$922D` | drawn from h->popups (digits computed, glyph tiles), 8x8; ROM: copied bytes + `$92DD` size byte |
| battleShadowEntry / battleShadowRender (1753 / 1698) | CF/EA8A, 1 entry (4 slots) | palette 1 from FF:9E0A tail (CtBattleObjPal1Tail), others from fxCgram; tile from a byte-search D1/5E82 ("upload routine not derived", battle_sprite_zorder.md source notes) |
| battleEnemyTrail (1272), trail in battleStanceRender | CF/E92C copies | same blitters as the cells |
| outside the walk: battleFxCloudRender (1664) | CD/2BFC entries 4-19 | drawn from the shipped bytes (fxOamCloud) -- already an OAM read; the MVP-shifted copies at 20+ are not drawn (the compose's own entries are, by the painter) |
| battleBracketRender (1844), battleTargetCursorRender (1883) | entries 0-3 (C1) | from brkOam/handOam structs = the bytes C1 writes |

Drawn by the battle compositor with NO OAM counterpart (BG / colour / port-side):
* plot()'s side channels (src/app/field.c ~1347): g_bObjPrioMask stamped from "pixels that CHANGED" (memcmp prevFb, e.g.
  battle_draw.c:1824-1830) rather than "pixels drawn"; g_bObjPalMask; the OBJ-on-sub-screen mix (g_bObjSubPrio);
  g_motOwn (the frames-between mod). These are PPU compositing derived from attr prio/pal, not content -- but the
  "changed" stamping is a port artefact a piece-drawing backend would not reproduce bit-for-bit (risk, sec. 4).
* The arena foreground repaint over cells (field_bcompose.c branch ~331-385), CtBattleFxFrontApply / CtBattleFxObjMath
  (BG3 priority tiles, colour math on OBJ palettes 4-7), battleMosaicApply (BG), battleCritFlashRender (651: a lerp to
  white on the BG before sprites with CT_CRIT_FLASH_PEAK = 28 "fb-mean" -- an eyeballed constant, not OAM; flag for its
  own audit), the HUD strip / message window (BG3).

## 4. Assessment: the smallest correct first step

What blocks "CtFrameObjs straight from a port-built `$0700`" today (DERIVED from secs. 2-3):
1. No port code produces names/attributes; `$11B0`, `$1D73`, `$1D39` and the list are not in the port's WRAM; the
   shadow/popups/effect objects/trail are host structs.
2. CtFrameObjs (branch src/core/frame.h) carries 8 palettes and a 512-tile image. The painter's colours are not always a
   shipped CGRAM row (enemy E4 rows + tail, flee factors palK, the flash fallback, palette-1 shadow tail) and its PC
   and dissolve pixels are not a VRAM image. Reading fxCgram/g_bObjVram instead is a behaviour change that needs proof
   each is equal (HYPOTHESIS: likely for most frames; the flee and the "no script" flash are the doubtful ones).
3. The priority mask is stamped on changed pixels; the 32/34 line limits are already modelled from the listing.

**Recommended step 0 (check-only, zero pixels):** port CE/F066 + CF/E83A as `battleOamBuild(const uint8_t* mem,
const CtBattleHost* h, uint8_t oam[0x220])`, run on the compose snapshot (gOamCmpMem/gOamCmpHost, src/core/battle/battle.c:5353),
and add a lockstep compare of `$0700-$091F` against the oracle at the NMI (the bytes CF/E300 ships), entries 4-127, on
the recipe fights (attract 087, GATO, the playthrough legs' fights). Needs: `$11B0` (CC/ED87 + CC/EDEB's enemy attrs --
battle_enemy_cells.md sec. 3; the port already computes the same names, src/core/battle/battle.c:405-411), `$73,obj`, the shadow /
popup / fx / trail state from the host structs (the ROM's bytes where the port keeps them: `$922D`, `$A3DF`, `$A240..`).
Grades positions, names, attributes, size bits, order and the shadow's 4-slot stride at once; first divergences are
the work list. Pin it with add-regress-check.

**Step 1 (the cut, pixel-identical by construction):** a recording mode of the painter. Every blitter already funnels
through battleObjCellBegin once per entry (battleBlitCell 611, battleFxDrawOam 1598, battleFxBlitTile 1524,
battleDissolveBlitCells 1384, the PC/enemy pose blitters, bracket/hand 1854/1907); make each emit one piece (x, y,
size, flips, prio, pal, owner, and its 16x16 colour-index block + its 16-colour RGB row) instead of plotting, reverse to
OAM order, and draw the list with the existing plot path (same plot order -> same pixels, same masks). This needs a
frame-struct extension: per-piece pixels or a per-frame tile pool, and a palette table larger than 8 rows (or a
per-piece row) -- the field's `tilePx[512]`/`pal[8]` cannot hold the painter's synthesized colours. Then, entry by
entry, swap the piece's pixels/colours for the ROM-shaped source (name -> g_bObjVram/fxObjChr tile, attr pal -> the
shipped CGRAM row) once step 0 and a pixel gate show equality; when all are swapped, the extension collapses into the
field's CtFrameObjs and one backend (fieldOamDraw, branch src/app/field_sprite.c:370) can draw fights too.

Risks: the "changed-pixel" priority stamping (a recorded piece must stamp exactly as now -- keep plot as the step-1
backend); the boot window (battleFieldOamOrder, g_bFieldOam -- already drawn via fieldFrameObjsFill on the branch);
`$CD2D` frames (no park: stale entries past the cursor stay visible on the cartridge -- HYPOTHESIS that any fight
shows this; unmeasured); the cloud's MVP copies at entries 20-35 (not drawn by the port; battle_fx_sprites.md sec. 5
says the combatants sit at 20+ -- whether the previous cloud's copies are visible is unmeasured); EE9F writes a whole
high-table byte at an unaligned cursor after an icon (1 entry) -- may clear neighbours' X bit 8 (HYPOTHESIS, read the
oracle); 32-sprite/34-tile limits apply per line to the real list, so a port list that differs in count changes pixels.

DERIVED: sec. 1 (ROM read here + cited notes), sec. 2 (source read), the table's ROM column. HYPOTHESIS: everything
marked so, and that step 0's compare will be close (the per-piece state exists, but its WRAM mirrors are partial).

## Open questions

* Frames with `$CD2D` set skip the park: are stale entries past the cursor visible on the cartridge in any fight?
* The cloud's MVP copies at entries 20-35: visible on the cartridge? (the port does not draw them)
* CF/EE9F's whole high-table byte at an unaligned cursor: does it clear a neighbour's X bit 8 on the oracle?
* battleCritFlashRender's CT_CRIT_FLASH_PEAK = 28 is not traced to the ROM: audit it.

## 5. Step 0 results (2026-12-18)

**What was built.** src/render/battle_oam.c `CtBattleOamBuild(mem, h, oam[0x220])`: the park CE/F066 and the compose CF/E83A
with every callee of sec. 1 (the list and its exchange sort, EB94's template groups, EAC5's cells, EDB8 -> EE9F / EE2C
/ EEEB, EDF7, EA8A, E92C), on the compose snapshot; it writes only the caller's image. The template `$11B0` and the
byte counts `$73,X` are rebuilt from the ROM (CC/ED87 + CC/EDEB, CC/E960 / CC/EA7E) because the port does not run
those boot writers; the high-table masks from CC:F4C4. State the port keeps in host structs is read there (shadow
flag `h->ascShadow`, afterimage countdown `h->trailCmp`, number rows `h->popups`, `$A028` = `h->composeHeld` because
the port copies `$CD29` into `$A028` before its compose point); with `h == NULL` the ROM's own bytes are read instead.
New names in src/core/battle/battle_ram.h: `BR_OAM_MIRROR` (0700), `BR_CELL_BYTE_COUNT` (1D7F), `BR_ENEMY_TEMPLATE_PAL` (988B),
`BR_CELL_OFFSET` (9F47), `BR_POPUP_ROW_ON` (A3D4), `BR_SHADOW_ON` (A5D8).

Two checks, both in docs/DEBUG_SURFACE.md:

* **ROM mode** -- `CT_ORACLE_LOGICAL=1 build/ct.exe --battleoamrom --from <state> --frames N`: the oracle steps the state;
  at each CF/E83A the WRAM and the mirror are snapshot, the builder runs with `h == NULL`, and its `$0710-$091F` is
  compared with the ROM's at CF/E77B (`$0900` aside: entries 0-3 are the menu's). This grades the derivation alone.
* **Port mode** -- `python3 tools/battle_oam_cmp.py [case|attract] [-v]`: Belthasar with `CT_BATTLE_OAMBUILD=<file>`
  (src/core/battle/battle_nmi.c battleOamBuildCheck, after battleOamUpload; the cloud's CD/2BFC moves applied when it ran) against
  `ct.exe --monitor O0:544` (the PPU OAM the frame's NMI shipped; `O` is new in src/verify/harness_probe.c) under the rule,
  entries 4-127 per field (Y, 9-bit X, name, attr, size; Y F0 on both = parked = equal). This grades the port's state.

**ROM mode: 0 differ everywhere measured.** GATO (saves/battle_re/gato_wait.state, tools/battle_ab.py's six drives:
821-1421 composes each); the 66 battle_ab combos (7 characters x 8 techs, items BD/BE/C0/C8, the base); the attract's
`attract_demo_battle_f1850` (302 composes / 600 frames), `attract_07d_battle_f4540` (600 / 600),
`attract_087_ice_f7700` (217 / 600); bat2 / bat3 / bat9_lake, roly_rider_battle, fx_lightning2_c920,
hetake_dissolve_anim_ppu, forest_battle_3hetake, gato_inbattle, fx_frog_heal_c975. Exercised: cells, number rows,
effect objects in front (087 ice: 259) and behind (Lucca tech 0 in battle_ab: 81), ground shadows, afterimages (087 ice:
8; Ayla tech 6: 89), front entries. **Not exercised: the status icon CF/EE2C** (0 in every run; poking an HP low did not
raise one) -- OPEN, its port is read from the ROM but ungraded. Pinned: regress check
`battle-oam-builder-on-the-cartridges-wram-vs-oracle` (087 ice, 600 frames, quick, 3 mutations killed). No builder
derivation bug remains open in the states measured.

**Port mode: no fight matches completely.** Lag 0 on every GATO case (the port's field frame = the cartridge's):

| case | frames | identical | differ | identical after item 3 (2026-12-18) | identical after items 4, 5, 7 (2026-12-18) | after item 1 (2026-12-19) |
|---|---|---|---|---|---|---|
| gato-idle | 821 | 511 | 310 | 791 | 820 | 821 |
| gato-attack | 1021 | 310 | 711 | 998 | 1020 | 1021 |
| crono-tech-0 | 1221 | 454 | 767 | 1140 | 1220 | 1221 |
| marle-heal | 1221 | 581 | 640 | 1143 | 1220 | 1221 |
| tonic | 1121 | 557 | 564 | 1035 | 1120 | 1121 |
| attack-with-marle | 1421 | 176 | 1245 | 1330 | 1420 | 1421 |
| attract fight 0 (0AD, lag 1736) | 374 | 0 | 374 | 366 (lag 1739, exact-match vote) | 369 -> 373 after item 8 | 374 |
| attract fight 1 (07D, lag 4424) | 628 | 0 | 628 | 618 (exact-match vote) | 627 | 628 |
| attract fight 2 (087, lag 7201) | 532 | 0 | 532 | 368 (exact-match vote) | 471 -> 531 after items 8, 9, 11 | 532 |

(After items 4, 5 and 7 every GATO case differed on one frame only, the boot's first upload: item 1. After items 8, 9
and 11 (2026-12-19) so did every attract fight. After item 1 (2026-12-19) every case, GATO and attract, is identical on
every frame graded.)

(The attract's lags are a nearest-frame vote: no built frame equals a shipped one.) Every first divergence is the
port's STATE, not the builder (the builder is exact on the cartridge's state, above). The work list:

1. **Boot: one frame early -- RESOLVED 2026-12-19.** (The port's first upload, f279 = battle f59 on GATO, laid the
   combatants where the cartridge still ships the field's OAM: entry 4 Y E0 on every case.) The gate is the NMI's mode
   byte `$7E`: CD/0C95 `LDA $7E / ASL / TAX / JSR ($0C83,X)` (**[ROM]** `0D0C95`; table CD:0C83 = 09F1, 088D, 088D), and
   CD/088D -- the fight's service -- first ships the mirror (CD/08B4 `JSL C1/0009` -> CF/E300, behind `$CE0F` and
   `$CD02`) and only then parks and composes (CD/0989-0993 CE/F066, CD/0997 `JSL C1/000C` -> CF/E58A -> CF/E83A)
   (**[ROM]** `0D088D`, `0D0989`). MEASURED on the rule's cartridge (saves/battle_re/gato_wait.state, `ct.exe --monitor
   7E007E:1,7E0710:4,7ECE0F:1,7ECD02:1 --diff --writer`; `--hookpc CFE300`, `--hookpc CFE83A`): `$7E` = 01 by
   **CD:039D** at f278 (the band's arm, the port's battleBootBandArm; `$CE0F` / `$CD02` 00 by D1:F271 / D1:F230 since
   f222); the first CF/E300 and the first CF/E83A are both at f279, one a frame from then on; `$0710` goes 20 E0 88 31 ->
   7E 60 08 3A at f279 (CF:EB60) and the PPU's OAM changes at f280. So the arm frame's DMA ships `$0700` as the boot left
   it (the field's entries), and the first compose is that NMI's own, shipped a frame later. The port's upload frames
   were already right (CtBattleNmiUploads: from the arm); its check built the arm frame's image from a copy
   battleOamComposeIfNone takes on the boot's frames, which is no CF/E83A run (`$7E` = 0: CD/09F1 composes nothing).
   Fixed in the check (src/core/battle/battle_nmi.c battleOamBuildCheck): a copy taken before battleBootBandArm builds nothing, the image
   is the port's WRAM mirror as it stands, and the first build is the arm frame's copy on the next NMI. (The pre-arm copy
   stays: the picture's boot window reads it -- g_bFieldOam keeps the field's OAM while the shown copy's frame is before
   the arm -- and the picture must not move.) The port's WRAM `$0700-$091F` at the arm is the cartridge's byte for byte
   on every case (the field's leftover, `E0E0E0E0` entries on the 087 fight). Measured (tools/battle_oam_cmp.py,
   identical frames before -> after): gato-idle 820 -> 821 / 821, gato-attack 1020 -> 1021 / 1021, crono-tech-0 1220
   -> 1221 / 1221, marle-heal 1220 -> 1221 / 1221, tonic 1120 -> 1121 / 1121, attack-with-marle 1420 -> 1421 / 1421;
   attract 0AD 373 -> 374 / 374, 07D 627 -> 628 / 628, 087 531 -> 532 / 532. Picture unchanged (tools/port_ab.py over
   the attract, 11400 frames: 5746 pictures, 0 differ). Pinned: the three battle-oam port-mode checks' counts, and a
   mutation on `battle-oam-cell-offsets-follow-the-action-poses-vs-rule-cartridge` (the gate removed).
2. **Entrance: the PCs' feet and cell offsets -- RESOLVED 2026-12-18 with item 3.** b60-b145: the port laid Crono's
   cells away from the cartridge's (read then as the run-in's foot path). It was the cell offsets: the entrance poses
   are the boot's C1/34A7 and the ladder's C1/3702 publishes, whose gathers the port did not run. With item 3's fix
   every frame from b60 to the first action (b261-b265) is identical on all six GATO cases (`-v`).
3. **Cell offsets `$9F47` (C1/1C4A's gather) are not the pose's -- RESOLVED 2026-12-18.** Derived on the rule's
   cartridge (`ct.exe --monitor 7E9F47:176 --diff --writer`, the gato-attack drive): every write of `$9F47..$9FF6`
   in the fight is `C1:1F6E` (the gather's position pass C1/1F5F-1F73), but for the boot wipe `CF:FB9A`. The gather
   has seven callers and one more entry: the PC walk C1/2F10 and the enemy walk C1/345D (the port had these two), the
   pose machine C1/4307 (every action pose, PC and enemy), the entrance / victory / defeat ladder C1/3702, the doomed
   seats' fallen poses C1/416A / 418B / 41AC (`$967B = D1:5F42[char * 4 + facing]`), and the boot's first publish
   C1/34A7-34CB, which runs X = 0..10 over the present combatants (`$96F5,X`) with `$967B = $A4DC,X` and enters at
   **C1/1C55**, past the type-3 test (`$9907,X` is FF there, CC/E366, so every combatant gathers). The port published
   the pose byte `$9907,X` at the five other sites by hand and never ran the gather, so `$9F47` kept the walks'
   idle offsets (GATO's attack, PC offsets after an action) or stayed zero (the attract fights, whose combatants are
   posed by the boot, the ladder and the scripts before any walk publishes -- the "X off by 8" was the same zero
   offset). Fixed by calling the ported gather at every site: src/core/battle/battle_walk.c `CtBattleCellGather(s, cmb, pose,
   typeGate)` (typeGate 0 = the C1/1C55 entry), called from battle_script.c (C1/4307), battle_pc_pose.c `CtBattlePcLadderTick`
   (C1/3702), `CtBattlePcLadderFallen` (C1/416A..41AC) and `battleBootFirstPublish` (C1/34A7; the boot's `$9907` of
   the enemies is now FF from battleMoveInit, CC/E366, as the PCs' was). The compose's copy keeps `$9F47` from ahead
   of the action's step with `$9907` (battleOamPosesBefore / battleOamPosesKeep), since the two are written together.
   Measured (tools/battle_oam_cmp.py, identical frames before -> after): gato-idle 511 -> 791 / 821, gato-attack
   310 -> 998 / 1021, crono-tech-0 454 -> 1140 / 1221, marle-heal 581 -> 1143 / 1221, tonic 557 -> 1035 / 1121,
   attack-with-marle 176 -> 1330 / 1421; the attract's fights now lay by an exact-match vote: 0AD 0 -> 366 / 374
   (lag 1739), 07D 0 -> 618 / 628, 087 0 -> 368 / 532. The port's picture is unchanged (tools/port_ab.py over the
   attract, 11400 frames: 5746 pictures, 0 differ): the painter derives its cells from the published pose, not from
   `$9F47`. What the cases still differ in is items 1, 4 and 5 and two new ones below (no cell offset is among them). Pinned:
   regress check `battle-oam-cell-offsets-follow-the-action-poses-vs-rule-cartridge` (gato-attack, full, 2 mutations
   killed).
4. **Effect object frames out of phase -- RESOLVED 2026-12-18 (with 5 and 7).** Seen as names E6/E8/EA a frame early
   and an object on the OAM a frame early (marle-heal f1367-f1497, GATO's attack). Derived: the port's LIVE effect-object
   bytes equal the cartridge's frame by frame (`ct.exe --monitor 7EA1B0:8,7EA2C0:8,7EA1A8:8,7EA1D8:8 --diff --writer` vs
   Belthasar's `CT_BATTLE_MEMMON=A1B0:8,A2C0:8,A1A8:8,A1D8:8`, marle-heal f1364-f1400: every byte, every frame; the
   writers CC:F287 the dwell's DEC, CC:F309 / CC:F358 the record's load, C1:4E08 / 4E0C the arm, C1:5FC9 op 70). The
   difference was the COMPOSE'S COPY: the cartridge's compose CF/E778 runs in the IRQ chain before the main loop's
   C1/40B9 `JSL CC/F278` (the dwell `$A1B0`, the offsets `$A260/$A270`, the frame `$A2C0`) and its script (ops 6E-71
   `$A1D8`, 73 / 74 `$A3DF`, D9 / DA `$AB5F`), so the mirror of frame F holds the frame F-1's stores (`$A2C0` 01 by
   CC:F358 at f1372, the frame's name on the OAM of f1374); the port took its copy (battle_nmi.c battleOamCompose) after
   its whole tick. The painter had it right already (h->fxObjCmp, the tick head's). Fixed: battleAscTick latches those
   bytes between the IRQ chain's work it runs first (the movers CF/EFED / CF/EFAF, whose orbit writes `$A3DF`'s depth
   CF/F7FC, the afterimage recorder) and the main loop's (battle_nmi.c battleOamMainLoopHead, called before C1/423A's pose
   tick), and battleOamCompose puts them into its copy. The points `$A240/$A250` are CF/ECC2's (the chain) and stay the
   copy's.
5. **Number row's last frame -- RESOLVED 2026-12-18.** `$A3D1` (ShowDamage's state) is cleared by the script's C1:5CEC
   (marle-heal f581, both sides); the cartridge's compose of f581 ran before it and laid the row (on the OAM of f582),
   the port's copy took the cleared byte. The same latch (item 4) carries `$A3D1`, `$A3D4` and the rows `$922D-$92E7`.
   And the port now lays the rows in WRAM as the ROM does: ShowDamage's second visit (battle_popups.c battleShowRowPut /
   battleShowRowsPut, called by op 50 in battle_script.c) stores each digit entry at `$922D + 16c + 4k` -- X = the
   origin (`$1D0C,Y`, + `$9708,Y` with `$A003,Y`, C1/5B4D-5B6E) + CC:F5C4[blanks * 4 + k], Y = `$1D23,Y` (+ `$9713,Y`),
   the digit CC:F90D[d] of CF/FDAD's decimal split (MISS 90 90 9A 9B, two blanks, C1/5B7E-5B95), attribute 31 / 39 for
   kinds 1 and 2 (C1/5B49, C1/5B9D-5BAF) -- the high byte `$92DD,Y` = 55 less each laid digit's bits (C1/5BF9-5CB5) and
   `$A3D4,Y` = 1 (C1/5CBA); the action's wipe clears `$A3D4` (CC/F08E). MEASURED before the change: the cartridge's
   `$922D` row of Marle at f524 `82 93 99 31` (C1:5CA7) where the port's WRAM kept F0. The builder's number row now
   reads those bytes in both modes (the h->popups stand-in is gone from src/render/battle_oam.c); the painter still draws
   h->popups.
6. Ground shadows: no mismatch seen.
7. **Palette phase of a flash -- RESOLVED 2026-12-18.** The cells' palette field `$993C,X` (CF/EB1E's `$9930,X`, X =
   cmb + 0C) has seven writers, found by byte search (`9D 3C 99` / `99 3C 99` / `8D 3C 99`): the flash ops 69 / 6A
   (C1/5DFC, C1/5E17, C1/5EA3, C1/5EAB, C1/5ED4: the script), the background program's op C9 (CD/1B82, `EOR #08`, run
   by CD/1609 after the NMI's line-64 wait, after the compose), the death CF/FE59 (C1/881C, the main loop) and the
   boot's CC/E6FD / CC/EAB2. All come after the compose in the frame, so the mirror holds the byte the frame before
   left -- as the painter's h->objPalCmp (taken at the tick head) does; the builder's copy took the live byte. Fixed:
   battleOamPrioBefore keeps `$993C` with `$99B5` at the tick head and battleOamCompose puts it into its copy.
8. **Render-list order for a few frames -- RESOLVED 2026-12-19.** (attract 0AD f1913, f1918, f2044, f2049: the same
   entries in another order, a combatant's front entry a frame early or late.) The list CF/E83F-E86E keys on `$1D17,Y`
   (the foot `$1D23 + cmb`) and takes the second, key-FE entry from `$A5C1,Y` (`$A5CD + cmb`), over the present
   combatants `$96E9,Y` (`$96F5 + cmb`). The byte that differed is the front flag. MEASURED on the rule's cartridge
   (`ct.exe --monitor 7EA5CD:11,7E1D23:11,7E96F5:11 --diff --writer` from saves/attract_cena_inicial_rule.state): every
   write is `C1:5824` (ops 27 / 28, the script), at f1912 (cmb 2 on), f1917 (cmb 0 on), f2043 (cmb 0 off), f2048 (cmb 2
   off), and each change is on the shipped OAM of the frame after next (f1913, f1918, f2044, f2049 still have the old
   list): the compose CF/E778 runs before the main loop's script. The feet and the presence bytes agree on both sides
   in that window. The painter had it right already (h->frontCmp / presCmp, taken at battleTickBody's head); the compose's
   copy took the live bytes after the port's script. Fixed: battleOamCompose puts h->frontCmp into `$A5CD` and h->presCmp
   into `$96F5` of its copy. Fight 0: 369 -> 373 of 374.

9. **Afterimage copies a frame out of phase -- RESOLVED 2026-12-19.** (attract fight 2, 087 ice, b271-b356: entries
   44-68, the copies' Y F0 on one side where the other lays them.) CF/E909-E91E: `LDA $A013 / BEQ`, the entry's id bit 6,
   `LDA $A186,X / BEQ` (X = obj = cmb + 0C: `$A192 + cmb`), then CF/E92C `DEC $AB7C,X` (`$AB88 + cmb`) and at zero
   `LDA $AB71,X / STA $AB7C,X` (the period `$AB7D + cmb`) and the four copies -- all inside the compose, i.e. in the IRQ
   chain, after the recorder CF/E756 and before the main loop's script. MEASURED on the rule's cartridge (`--monitor
   7EAB88:11,7EA192:11,7EAB7D:11 --diff --writer`): the arm `A4 05 03` (C1/6948-6973) at f7471 leaves `$AB88` = 01,
   CF:E939 reloads 03 at f7472 (the copies on the OAM of f7473), CF:E931 steps 02 / 01 on f7473 / f7474, and so on every
   third frame. The port (CT_BATTLE_MEMMON=AB88:3,A192:3, the same frames at offset 7201) armed at f270 and stepped the
   countdown after its script in the same tick: 03 on its arm frame, every copy a frame early. Fixed: battle_script.c
   battleTrailCompose runs after battleTrailRecord, before the script (gated on `$A013`, `$96F5 + cmb`, `$A192 + cmb`,
   and h->composeHeld for CF/E764), so the port's `$AB88` is the cartridge's frame by frame; the builder takes its verdict
   and the points it read (h->trailCmp / trailXCmp / trailYCmp: the copy is taken after the script, whose `A4` / `A5`
   rewrite `$A192`, `$AB88` and the history). The picture is unchanged by construction: the step publishes trailShown
   itself, and its verdict and points are the ones the painter read before (the old step at tick N's end and the
   re-read of the points after tick N + 1's record, which is gone: tools/port_ab.py over the attract, 11492 pictures, 0
   differ). Fight 2: 471 -> 528 of 532.

11. **An effect object a script teleports, the frame of the write -- RESOLVED 2026-12-19** (new, attract fight 2 b362 =
   f7563: entries 4-7, 21-22 at (63,F1) on the cartridge, (6C,07) on the port). MEASURED: `$A240/$A250` equal on both
   sides at offset 7201; `C1:565F` (ops 19-1B on an effect object's track, C1/5652-5664) moves object 1 from (7F,23) to
   (88,39) at f7562, and the OAM of f7563 lays it at the old point plus its offsets (E4,CE). The script is after the
   compose; the painter already kept the old point (battle_script_place.c gFxPosScript -> h->fxObjCmp), the copy took the new
   one. Fixed: the same marks go into the copy (gOamFxPosScript / gOamFxPreX/Y, applied in battleOamPosesKeep beside the
   feet's gOamPosScript). Fight 2: 528 -> 531 of 532 (b272 and b417, list-order frames, went with item 8).

Pinned (items 8, 9, 11): regress check `battle-oam-attract-fights-front-flags-and-afterimage-steps-vs-rule-cartridge`
(`tools/battle_oam_cmp.py attract`, full, 3 mutations).

10. Item 1, measured: the cartridge's first battle-NMI DMA (CD/08B4 `JSL C1/0009` -> CF/E300) at the arm frame ships the
   mirror before any compose of the fight (the frame service CF/E58A starts that frame, after the DMA: CD/0997), i.e.
   the field's leftover entries (Y E0); HYPOTHESIS (not traced): the port's check ships a copy its
   battleOamComposeIfNone (battle.c, every tick) made on a boot frame before the arm, which the ROM does not make. Not changed: the painter's boot window reads CtBattleBootArmFrame, so a
   fix there is a picture change that needs the cartridge's picture of that frame first. (2026-12-19: traced and
   resolved in the check alone, the copy kept for the picture -- item 1.)

Open, beside the status icon: CF/E8DF and CF/E8E8 read `$C5` and `$C7` as 16-bit words; the builder keeps them as
bytes, i.e. takes `$C6` / `$C8` as 0 (no writer of theirs was derived; ROM mode agrees at every compose measured).
Item 4 is now the ROM's state in the compose's copy (2026-12-18); items 8, 9 and 11 since 2026-12-19; item 1 since
2026-12-19 (every case, GATO and attract, is now identical on every frame graded; no port-mode item is open).

Commands: `python3 tools/build.py`; `CT_ORACLE_LOGICAL=1 build/ct.exe --battleoamrom --from
saves/attract_087_ice_f7700.state --frames 600`; `python3 tools/battle_oam_cmp.py` (all cases + attract, ~10 min; `-v`
lists each differing frame); `python3 tools/regress.py --only battle-oam-builder-on-the-cartridges-wram-vs-oracle`.

## 6. Step 1 design: the painter records, a backend draws (2026-12-19)

The cut of sec. 4 "Step 1", pixel-identical by construction. No behaviour moves: the pieces are what the painter plotted,
in the order it plotted them.

**The struct** (src/core/frame.h, next to CtFrameObjs): `CtFramePieces` = `n` + `CtFramePiece e[CT_FRAME_PIECES_MAX]`
(1024) + `limits` (the host asks for the PPU's per-line OBJ limits on this list). A piece is one of three kinds:

* `CT_PIECE_OBJ` -- one OAM entry as the painter drew it: `x`, `y` (the entry's top-left as the painter opened it,
  signed, rows already wrapped at 256), `size` (8 or 16), `hflip` / `vflip`, `prio` (the OBJ priority its pixels take,
  plot's `g_bObjSubPrio`; -1 = not a battle sprite's), `pal` (the OBJ palette, `g_bObjPalCur`; -1 none), `owner`
  (the frames between's owner, `g_motOwn`), `px[16][16]` (its colour indexes in SCREEN layout -- flips, the dissolve's
  dither, the clips the blitter made already applied; 0 = no pixel) and `rgb[16][3]` (its sixteen colours as RGB888,
  converted from the BGR555 row the painter chose: a CGRAM row, an E4 record + tail, a flee-scaled copy, the flash
  row -- whatever it computed). `order` keeps the blitter's plot order (0 = rows, top to bottom; 1 = the 2x2 8x8 quads
  TL, TR, BL, BR, each row by row in the SOURCE tile, its destination flipped), so the replay's plot calls come in the
  painter's sequence (the frames between's `spx` list is order-sensitive at its cap).
* `CT_PIECE_SNAP` / `CT_PIECE_STAMP` -- the painter's "changed pixels" priority stamping (sec. 3, the risk of sec. 4):
  where it did `memcpy(prevFb, fb)` it records a SNAP, where it did `memcmp(prevFb, fb) -> g_bObjPrioMask = pr` a STAMP
  with `prio = pr`. The backend does both on its own canvas at that point of the list, so the stamp sees exactly the
  pixels it saw before. These are replay instructions, not OAM entries; they carry no pixels.

**Where recording starts and ends** (src/app/field_bcompose.c): the list is cleared after the arena and the crit flash.
The combatants are recorded where they were drawn (after `fieldBootObjSheet`; on the boot's pictures the entries of the
field's last OAM take their place, `fightBootFigures`, since 2026-12-23), then the cloud, the bracket and the hand (formerly drawn after the foreground repaint; they read only the host
and the WRAM page, which the repaint does not touch) with the context their draw had (`g_bObjPrioMask` set, `g_mot`
NULL). `nCmb` marks the combatants' end. Then the backend: `CtFramePiecesLimits` lists every OBJ piece through
`battleObjCellBegin` mode 1 and runs `battleObjCellLimits` (the old listing walk, which ran the painter a second time
with plotting off); `CtFramePiecesDraw(fp, 0, nCmb, fb)` draws the combatants; the foreground repaint; then
`CtFramePiecesDraw(fp, nCmb, n, fb)`. The battle-shot (`field_battle.c`) and the render test (`field_tests.c`) record
and draw in one go.

**How replay keeps the side channels identical.** The backend draws a piece exactly as the blitter did: it sets
`g_bObjSubPrio`, `g_bObjPalCur`, `g_motOwn` from the piece, calls `battleObjCellBegin(x, y, size)` (mode 2: the same
sequence number, the same keep row, so the 32/34 limits drop the same slivers), calls `plot()` for each non-zero index
in the recorded order with the colour `rgb[v]`, and `battleObjCellEnd()`. plot() is unchanged, so the picture,
`g_bObjPrioMask` (per-pixel and the SNAP/STAMP changed-pixel pass), `g_bObjPalMask`, the sub-screen mix
(`g_objSubDone`) and `g_mot` come out the same. The painter's per-call state (the static caches, `CtMotSprite`'s
registrations) runs once a frame as the drawing walk did; the listing walk, which ran it once more with plotting off,
is gone: its only output was the entries' (x, y, size), which the list now gives.

**Not recorded** (no OAM counterpart, sec. 3): the arena, the mosaic, the crit flash, the effect layer, the foreground
repaint, the HUD and the boxes. The boot's field OAM (`CtFrameObjs`) is a frame part, and its entries are pieces since 2026-12-23.

**Cost.** Memory: 1024 pieces x 320 bytes = 320 KB static (the old listing table stays at 256 entries -- the list's
first 256 OBJ pieces, as before). Time: one painter run instead of two; the replay adds a 256-pixel copy per piece.
Measured: sec. 6.1.

### 6.1 Results (2026-12-19)

* **Recorded** (every OBJ entry the painter draws): battleBlitCell (the PC cells through ctAnimengPcBlitOn /
  battleBlitCellEB60, the enemy cells battleEnemyPoseBlitT, both afterimages, the status icon, the ground shadow, the
  bracket), battleDissolveBlitCells (the corpse, its dither and packets folded into the colour indexes),
  battleFxBlitTile (the number rows' glyphs), battleFxDrawOam (the effect objects CF/EDB8 / CF/EDF7 and the cloud
  CD/2BFC) and the target hand. **Left out: none.** The only reads of the picture inside the painter were the priority
  pass's memcpy / memcmp, now SNAP / STAMP marks the backend runs on its own canvas.
* **Pixels.** `tools/port_ab.py` main vs this branch over the attract (`--scene 433`, 9,000 frames, three fights):
  4,546 pictures, 0 differ. The same port-against-port comparison over `tools/field_picture_cmp.py`'s cases (both
  builds from each case's start state and pad, every picture it shoots, no oracle): 77 cases, all identical -- among
  them every battle picture of the suite's field-picture checks on legs below 119 (shadows, the mist, the status
  icon, the corpses and dissolves, the afterimages, the boot, the hand under the mist).
* **Cost.** CPU time of the attract run (headless, the run port_ab makes): main 39.0 / 39.3 s, this branch 38.9 /
  40.7 s -- no difference outside the run-to-run noise (the fights are a small share of the 9,000 frames; the painter
  now runs once a frame instead of twice, the replay adds a copy of each piece's 256 indexes). Memory: 320 KB static
  for the list.

## 7. Step 2: pieces from the OAM, measured (2026-12-19)

**Question.** Can the painter's pieces (`CtFramePieces`, sec. 6) be replaced by the port's own built OAM (`$0700-$091F`
from `CtBattleOamBuild`, sec. 5) rendered through the port's OBJ VRAM image and CGRAM? Measured per owner class before
any change of source; nothing in the picture was changed.

**How.** `CT_BATTLE_PIECESCMP=1` (src/app/field_bpieces_cmp.c, called from src/app/field_bcompose.c before the backend draws):
for every battle picture it takes the OAM image the port's NMI shipped that frame (`CtBattleOamShipped`, the builder's
image as the check keeps it, entries 0-3 from the menu's hand / bracket), renders each entry through the port's OBJ VRAM
(`g_bObjVram` below word `$1800`, `g_fieldVram` above: the boot sheet) and the shipped CGRAM (`fxCgram`, OBJ rows at
`$100`), and compares, class by class, with the pieces of that class drawn alone on an empty layer. Every OAM entry
carries a tag the builder set where it wrote the entry (`CtBattleOamBuildTags`: cell, number row, icon, effect, shadow,
trail, cloud); every piece carries the class the painter was in when it recorded it. Pixel differences are split into
coverage (one side opaque, the other not), index (both opaque, different colour index) and colour (same index, different
RGB). `tools/battle_pieces_cmp.py` runs the GATO cases of `tools/battle_oam_cmp.py` (seeded with the fixture's VRAM,
`CT_SEED_VRAM`, see below) and the attract (`--scene 433`); `--oracle <case|attract-fight-N> <b,..>` adds the cartridge
(the oracle's `.oam` / `.vram` sidecars: its OAM, OBJ VRAM and CGRAM rendered the same way) as a third side.

**Results** (pictures identical / pictures where the class drew; GATO = the six cases gato-idle, marle-heal,
gato-attack, attack-with-marle, ... of battle_oam_cmp; attract = its three fights, 373 / 627 / 531 pictures):

| class | GATO (6 cases) | attract | what differs | port OAM+VRAM+CGRAM vs cartridge |
|---|---|---|---|---|
| enemy | all, every case | 373/373, 627/627, 531/531 | nothing; 0 pieces off their CGRAM row | equal (oracle, every sampled frame) |
| fx (effect objects) | all (15-253 a case) | 220/220 (fight 2) | nothing | equal |
| popup (number rows) | all (171 in gato-attack) | 57/57 each fight | nothing | equal |
| cloud (CD/2BFC) | not drawn | 256/256 (fight 1) | nothing | equal |
| hand | 12/12 ... 18/18 | not drawn | nothing -- but only because the GATO seed's field VRAM still holds the hand tile at names 00/01/10/11 | the port's image lacks the boot UI upload (below) |
| pc | 15/~1000 (empty frames only) | 15/373, 15/627, 15/531 | coverage + index (colour 110 / 41 px in fights 0 / 2) | tiles differ |
| trail (PC afterimage) | not drawn | 0/29 (fight 2) | coverage + index | tiles differ |
| shadow | 0/9, 0/18, 0/9 ... | 0/42, 0/247 | coverage + index; every piece off its CGRAM row | tiles differ |
| bracket | 0/440 ... 0/741 | not drawn | coverage + index | tiles differ |
| dissolve, status icon, flee | not drawn in any measured fight | -- | -- | not measured |

**The cartridge.** The three-way run (`--oracle`) on gato-idle (b100, 142, 300, 816), marle-heal (10 frames),
gato-attack (8), attack-with-marle (6) and attract fights 0 / 1 / 2 (6 / 8 / 11 frames): **pieces against the cartridge 0
pixels for every class sampled** (pc, enemy, fx, popup, shadow, trail, cloud, bracket; 136 class-frames). The port's
OAM render against the cartridge: equal for enemy, fx, popup and cloud; for pc, trail, shadow and bracket the entries'
tiles differ, the CGRAM does not (the only CGRAM colours differing are 0.13-0.15, BG rows no OBJ entry uses). So the
painter's pieces are the cartridge's truth everywhere measured; the port's OAM (positions, names, attributes) is right
for every class; what falls short is the port's OBJ VRAM image.

**Why each class differs (confirmed by the dumps, `CT_BATTLE_PIECESCMP_DUMP`).**
* **pc, trail:** `g_bObjVram` is updated by `battleObjUpload` for the enemy groups 1-3 (combatants 3-10), the effect
  sheets (group -3) and the dissolve (-2) -- never for the PCs' group 0. The PC cells (and the afterimage, which reuses
  them) are drawn from the anim engine's sheets, not from a VRAM image, so the OAM's names point at tiles the image does
  not have.
* **shadow, bracket, hand:** the boot's UI uploads (CC/E047-E147, CC/E22E) are not mirrored into `g_bObjVram`. Measured
  on the oracle: shadow D1/5E82 at word `$0020` (names 02/03), bracket corner D1/5EC2 at `$0060` (06/07/16/17), hand
  FF:9CF0 at `$0000`. The shadow's palette-1 tail: the port's CGRAM row 1 is zero except colours 13-15, so every shadow
  piece counts as "off its row", but the shadow tile uses only colour 15, which equals CGRAM row 1's colour 15 (colour
  difference 0).
* **GATO without the seed:** `--loadwram` fixture runs set `g_fieldVramReal = 0` (no image at all) unless `CT_SEED_VRAM`
  gives one; then enemy and fx differ too, against whatever the field VRAM held. The tool seeds from the fixture's
  `gato_wait.state` (`-noseed` measures without).

**The hypotheses of the task, status.**
* Enemy E4 palette rows + tail: **not a difference** -- 0 enemy pieces off their CGRAM row on every picture, palette 4
  included (the flash rows equal CGRAM row 4).
* Palette-1 shadow tail: **real but invisible** -- the tail is zero, the shadow uses only colour 15 (above).
* PC / dissolve pixels not a VRAM image: **confirmed for the PCs** (above); the dissolve was not exercised (0 dissolve
  pieces in every measured fight) -- HYPOTHESIS that it would match, since `battleObjUpload` mirrors group -2.
* Flee factors `palK`, the flash fallback (no-script path): not exercised -- HYPOTHESIS, not measured.

**Decision: no source swap.** The classes identical on every measured frame (enemy, fx, popup, cloud) are already, in
substance, VRAM/CGRAM-sourced in the painter (it reads the same uploaded tiles and rows), so swapping their storage
gains nothing yet and would need the builder on the picture path (today it runs check-only at the NMI head) plus a
fallback for runs with no VRAM image (the seeded fixtures, `CT_BATTLE_OBJVRAM=0`). The hand is identical only by the
seed's coincidence. The picture stays as it was: `tools/port_ab.py` main vs this branch over the attract, 4,546
pictures, 0 differ.

**Next.** (1) ~~Mirror the PC group-0 uploads and the boot UI uploads into the OBJ VRAM image~~ -- done, sec. 7.1;
(2) run the builder on the picture path; (3) switch the storage class by class where the measure is 0 (now every class
measured); (4) fold into `CtFrameObjs`. Exercise the dissolve, the status icon and a flee before switching those.

**Pinned.** `battle-pieces-vs-built-oam-through-vram-and-cgram` (tools/regress_checks.json, full tier): the per-class
lines of gato-attack and the attract, as measured -- since sec. 7.1 every class identical on every picture (re-pin only
when a piece's source is switched, each move explained).

### 7.1 The image's missing uploads, mirrored (2026-12-19)

The port's OBJ VRAM image (`g_bObjVram`, fight_obj_vram.c) now receives, as the cartridge's VRAM does:

* **The PC seats, CF/E3F8 group 0** (`$A4` = 0, `$E5` set, `$A013` clear): two DMA runs, channel 7, from the OBJ
  mirror the gather C1/1C4A builds -- CC:F957 / CC:F95F (sources in `$7E`), CC:F967 / CC:F96F (VRAM words), CC:F977 /
  CC:F97F (bytes): `$7E:64AD` x `$100` -> `$0080` (names 08-0F) and `$7E:66AD` x `$500` -> `$0180` (names 18-3F). The
  three seats' cells (CC:F941[cmb] = `$64AD` / `$67AD` / `$68AD`) all lie in them; names 00-07 and 10-17 (`$7E:65AD`,
  the UI's) are never shipped. The image copies the port's mirror bytes literally (the PC sheets are ROM, E4:2000[3 *
  id], so the port's gather writes the cartridge's bytes). MEASURED on saves/gato_inbattle.state: each of the four
  groups' runs equals the cartridge's VRAM there.
* **When, in the entrance.** The copier's loop C1/367D-3699 (`JSR C1/007E` the frame's wait, `JSL CD/0009`, `JSR
  C1/369A`) alternates C1/369A's two calls: `INC $E5`, then (the next frame) `STZ $E5`, the seats' gathers, `STZ $A4`.
  The NMI between them ships group 0 -- the mirror as the PREVIOUS gathers left it. From the main loop on the port's
  battleUploadService is that NMI; before it (the entrance, `h->frames <= battleBootIntro`) CtBattlePcLadderTick
  carries the ship, at the head of the `STZ $E5` call. Shipped on the frame of the `INC $E5` instead, the image showed
  each new pose a picture early (gato-attack b74 / b84 / b94 / b104, attract 12 pictures a fight; `--oracle`: the
  pieces equal the cartridge there).
* **A seat's own upload, CF/E481** (`$A012` = 1, the combatant `$9679`, type < 3): its two runs from the tables
  `$A654` / `$A66A` (sources), `$A680` / `$A696` (VRAM), `$A6AC` / `$A6C2` (bytes), which the boot's CC/EF38-F026 fills
  for each combatant present (`$96F5`): lengths by type (CC:F9DF / CC:F9E9), sources and words by combatant (CC:F987 /
  CC:F99D, CC:F9B3 / CC:F9C9; a type-2 combatant's are fixed, CC/EF50-EFCD). MEASURED on saves/gato_inbattle.state:
  seat 0 `$64AD` / `$66AD` -> `$0080` / `$0180`, seat 1 `$67AD` / `$69AD` -> `$0200` / `$0300`, `$100` bytes a run;
  the absent seat 2 all zero. (The enemies keep the image's own path, battle_enemy_cells.md.)
* **The boot NMI's UI tiles**, the step machine `$98CA` (CC/E000, one step an NMI from the resume): step 1 (CC/E047-E0A1,
  after FF:8C60 x `$1000` -> `$5800`, BG) D1/5EC2 x `$40` -> `$0060` (the bracket's corner, names 06 07) and D1/5E82 x
  `$40` -> `$0020` (the shadow, 02 03); step 2 (CC/E0EB-E147 among the strip's BG uploads, and CC/E1A9 `JSR CC/E22E`)
  D1/5F02 x `$40` -> `$0160` (16 17) and -> `$0120` (12 13), FF:9CF0 x `$40` -> `$0000` (the hand, 00 01) and FF:9D30 x
  `$40` -> `$0100` (10 11). MEASURED on the rule's cartridge (saves/battle_re/gato_wait.state, `100:8` then idle,
  PEEK_SHOTS 272-282): `$98CA` 01 02 03 04 on shots 276-279; D1/5E82 at `$0020` and D1/5EC2 at `$0060` from 277,
  D1/5F02 at `$0120` / `$0160` from 278, the sheet `$7E:2D00` at `$1800` from 279 -- so steps 1 and 2 are the two
  frames before step 3's (CtBattleBootSheetFrame): the port ships them on `battleBootResumeFrame + 1` / `+ 2`. (CC/E290,
  FF:9D70 -> `$0060` and FF:9DB0 -> `$0160`, follows CC/E22E's RTS and has no `JSR` caller in bank CC.)

**The measurement after** (tools/battle_pieces_cmp.py; pictures identical / pictures where the class drew):

| class | gato-attack | attract fight 0 / 1 / 2 | before |
|---|---|---|---|
| pc | 1021/1021 | 373/373, 627/627, 531/531 | 15/1021; 15/373, 15/627, 15/531 |
| shadow | 9/9 | 42/42, --, 247/247 | 0/9; 0/42, 0/247 |
| bracket | 440/440 | not drawn | 0/440 |
| hand | 12/12 | not drawn | 12/12 (the seed's coincidence; now the boot's own upload) |
| trail | not drawn | 29/29 (fight 2) | 0/29 |
| enemy, fx, popup, cloud | all | all | all |

Every GATO case of battle_oam_cmp (gato-idle, gato-attack, crono-tech-0, marle-heal, tonic, attack-with-marle) and the
three attract fights: 0 pictures with the layer differing, except **marle-heal: pc 1208/1221** -- b60-b72, the fight's
first 13 pictures. There the PIECES are wrong and the image right (`--oracle marle-heal`: oam-vs-cart 0, pieces-vs-cart
409 px): the case pokes Marle into seat 0 of Crono's field state, and until the entrance ladder's first ship the
cartridge's VRAM under the seat's names is the field's (MEASURED, the case's cartridge run: words `$0080-$00FF` /
`$0180-$03FF` equal those of f215, before the fight, through f293 = b72, and the mirror from f296), while the painter
draws the seat's published pose. In gato-attack the same pictures match (pieces-vs-cart 0 at b72-b75): HYPOTHESIS, the
field's tiles there are Crono's and equal his first battle pose. The source switch (step 3 above) would end this
difference by construction. The shadow's "not on their palette's shipped CGRAM row" count is unchanged (the palette-1
tail, above: colour 15 only, no pixel). `--oracle`: gato-attack b74, b84, b94, b104, b300, b500 and attract fights 1 / 2
(b34, b36, b38, b100, b150, b200, b300, b400): the port's OAM render against the cartridge 0 px for every class drawn.
The picture is unchanged: tools/port_ab.py main vs this branch over the attract, 4,546 pictures, 0 differ (the image is
a check's input and the enemies' tile source; their words are untouched).

## 8. Step 3: the source switch -- the pieces from the OAM (2026-12-20)

**What moved.** The builder is on the picture path: battle_nmi.c battleOamBuildCheck builds the mirror `$0700-$091F` from
the compose's copy at every NMI head of a fight (before, only under `CT_BATTLE_OAMBUILD` / `CT_BATTLE_PIECESCMP`) and
keeps the image the last OAM-shipping NMI sent with each entry's tag (`CtBattleOamShipped`). In the compose
(src/app/field_bcompose.c), after the painter recorded the pieces and before the line limits, `CtBattlePiecesFromOam`
(src/app/field_bpieces_oam.c) gives each recorded OBJ piece what its OAM entry shows on the PPU:

* the pixels: the entry's name (bit 8 from the attribute: the second table at word `$1000`; a 16x16 takes the names n,
  n+1, n+16, n+17 with the PPU's wrap inside the row and column) through the fight's OBJ VRAM image (`g_bObjVram`
  below word `$1800`, the field's image past it: the boot's sheet), the flips applied;
* the colours: the attribute's palette row of the shipped CGRAM (`h->fxCgram`, OBJ rows at `$100`);
* the palette and the OBJ priority: the attribute's (bits 1-3, 4-5; a piece drawn where no priority is kept stays -1).

The list stays the painter's: its order (the walk's, back to front), the frames between's owner of each piece, the
priority pass's SNAP / STAMP marks, the line limits' listing -- so `battle_pieces.c` and `plot()` run as before. A
piece is paired with the first entry, 127 down to 0, not yet paired, of its class (the builder's tag: cell PC /
enemy, number, icon, effect, shadow, trail, cloud; entries 0-3 the host's bracket / hand latch) at its place (x mod
512, y mod 256, size, flips). The walk lays entries in that order (a number row's digits too, since 2026-12-22:
battle_enemy_cells.md, "A number row's own order"). On every picture measured every piece found its entry. (Since
2026-12-23 the entry comes from the builder's own list, by combatant, kind and place in the run: object_list_above_oam.md
sec. 8. The search by place is `CT_FIGHTLISTCHECK`'s.)

**Where the painter stays.**

* **No image.** A fight with no OBJ VRAM image (a WRAM seed without `CT_SEED_VRAM`: `--loadwram` / `--battletest`
  fixtures, tools/battle_picture_seq_cmp.py; `CT_BATTLE_OBJVRAM=0`) draws the painter's pieces, as
  do the battle-shot (field_battle.c) and the render test (field_tests.c), which have no NMI.
* **A corpse's dissolve: MEASURED, the OAM path is wrong.** tools/roly_dissolve_cmp.py with the image seeded
  (`CT_SEED_VRAM` = roly_rider_battle.state) and `CT_BATTLE_PIECES_OAMALL=1`: the corpse stays whole from the OAM
  (440 px from +10 to +42) where the cartridge thins it (428, 324, 185, 47, 16); with the dissolve on the painter the
  run is the cartridge's at every sampled frame. The image takes the corpse's region only at the dissolve's end
  (battleObjUpload group -2), not CD/3ED2's level-by-level packets, which the painter folds into its pixels. Done in
  sec. 9: the packets reach the image and the class is the OAM's.
* **The status icon: not measured** (no fixture with an image draws one: Hypno Wave on GATO, tools/battle_ab.py tech 2 1
  run to f1500 with the image seeded, draws no icon). HYPOTHESIS: its names (`$1A8` ...) are in the image. Confirmed and
  switched since: object_list_above_oam.md sec. 8.2 (an enemy never has an icon, which is why GATO drew none).
* **The port's own hurt flash** (battle.c's fallback route, no parsed script: `fxFlashPal` with the combatant's
  `fxScriptFlashMask` bit clear): no OAM attribute carries it (the builder lays `$993C`); the painter draws op 69's ROM
  row (battleFlashPalFor(h, -1)). Fired on no picture measured.

A run-off's fade is the OAM's too, and switched: the painter scales an enemy's E4 record by `h->palK`, the objslot
service (objslot.c) writes the same factor into the live page the NMI ships. MEASURED, tools/battle_picture_seq_cmp.py
forest-flee with the image seeded: 301 of 301 pictures the cartridge's with the enemies under the factor from the
painter (1,176 pieces kept) and from the OAM (`CT_BATTLE_PIECES_OAMALL=1`: switched, none changed).

**Results.**

* tools/port_ab.py main (4a54180) against the branch over the attract: 4,546 pictures, 0 differ.
* `CT_BATTLE_PIECES_SRCTRACE=1` (each piece's painter content against its entry's): every piece switched, none kept, on
  the attract's fights (53,180 pieces) and the six GATO cases (seeded); pixels, colours, palettes and priorities equal
  for every class but two: marle-heal's pc on b60-b72 (below) and pieces of the cloud and the effect objects lying
  wholly or partly off the picture (y 240, -15: the painter recorded no pixel where it clipped; plot() clips the
  same rows, port_ab 0).
* **marle-heal's first pictures now show the cartridge.** tools/battle_pieces_cmp.py --oracle marle-heal 60..74, 100:
  pieces-vs-cart 0 px for pc and enemy on every picture (before: 409 px on b60-b72, the painter drawing Marle's
  published pose where the cartridge shows the field's tiles still under the seat's names). Pinned:
  battle-pieces-marle-heal-first-pictures-show-the-fields-tiles-vs-rule-cartridge.
* battle-pieces-vs-built-oam-through-vram-and-cgram is re-shaped, not dropped: its class lines still lay the
  PAINTER's recorded pieces (the list's scaffold and the fallback) against the OAM; a line per fight grades the pieces
  the picture draws (`the picture: n pictures, 0 differing from the OAM layer; pieces from the OAM s, left the
  painter's k`). The `--oracle` dumps carry the drawn pieces.

**Measurement switches.** `CT_BATTLE_PIECES_SRC=painter` (the painter's pieces, as before), `CT_BATTLE_PIECES_OAMALL=1`
(the classes above from the OAM too), `CT_BATTLE_PIECES_SRCTRACE=1|2` (docs/DEBUG_SURFACE.md).

**Next.** The painter's pixel work is still the fallback (no image, dissolve, icon, fallback flash) and its walk still
the list's scaffold, so none of it is dead yet. (1) Mirror the dissolve's packets and measure the icon, then switch
them; (2) a WRAM-seeded fight's image (`CT_SEED_VRAM` everywhere the fixtures can give one); (3) build the list from
the OAM alone (order 127..0, the priority from the attribute, the owner from the tag's combatant) and drop the
painter's pixels; (4) fold into `CtFrameObjs` and one backend.

### 8.1 Step 4, the storage: the fight's sprites in `CtFrameObjs` (2026-12-20)

**The fit.** The field's sprite part (src/core/frame.h `CtFrameObjs`: 128 entries, `tilePx[512]` as colour indexes, `pal[8]`
as RGB888) holds the fight's shipped OAM without a change to its shape or to the field's readers:

* 128 entries: the OAM's, entries 4-127 from the shipped image, 0-3 from the host's hand / bracket latch
  (`CtBattleOamEntryAt`; where neither is shown, the image's own bytes, which no piece points at).
* 512 tiles: the fight's names are 9 bits with the second table at word `$1000` (`CtBattleObjPix`), i.e. name n at
  word n x 16 -- the field's OBSEL 00 layout, so `tilePx[n]` is name n (the fight's image below word `$1800`, the
  field's past it, as `CtBattleObjVramWord` reads). A 16x16 takes its 2x2 names with the PPU's wrap inside the row and
  the column, the same formula as the field's reader (field_sprite.c fieldOamDraw).
* sizes: the fight's entries are 8x8 or 16x16 (the high table's size bit as `CtBattleOamEntryAt` reads it; the OAM
  rendered that way is the cartridge's picture on every sampled frame, tools/battle_pieces_cmp.py --oracle `oam-vs-cart
  0 px`, sec. 7-8); `CtFrameObj.size` is 8 or 16. No 32x32 entry was met.
* 8 palettes: the shipped CGRAM's OBJ rows (`h->fxCgram` + `$100`), converted as the painter and the field convert.

What the entries cannot carry stays on the piece list (frame.h `CtFramePiece`, the side record): the painter's order and
the SNAP / STAMP marks among it, the plot order (rows / quads), the place as painted, whether a priority is kept at all
(-1) and the frames between's owner (an int32 there, the field's `owner` is a field object index). The place was
measured derivable from the entry (x as the signed 9 bits, y - 256 when y > 256 - size): 0 of the attract's switched
pieces differed (port_ab run, >= 32,768 pieces); it stays the piece's because a mod's picture was not measured.

**What moved.** `CtBattlePiecesFromOam` (src/app/field_bpieces_oam.c) fills the fight's `CtFrameObjs` (`frameObjsFill`) and,
instead of copying each switched piece's pixels and colours into it, points the piece at its entry (`src =
CT_PIECE_SRC_OBJS`, `obj` = the entry's index). The compositor (src/render/battle_pieces.c `CtFramePiecesDraw`) reads such a
piece's pixels from `tilePx` through the entry's name and flips, its colours from `pal[entry.pal]`, its palette and its
priority (when the piece keeps one) from the entry. The pieces check reads resolved copies (`CtFramePieceResolve`).

**What is left as `CtFramePieces` pixels** (`src = CT_PIECE_SRC_OWN`): the painter-only classes of sec. 8 (a corpse's
dissolve -- the OAM's since sec. 9 --, the status icon -- since object_list_above_oam.md sec. 8.2 --, the port's own fallback hurt flash), every piece of a fight with no OBJ VRAM image, the
battle-shot and the render test; the boot's pictures are pieces of their own `CtFrameObjs` (`fightBootFigures`). Next as before: those classes from the OAM, then the list from the OAM alone (the side record shrinks
to the marks), then one backend for the field's and the fight's entries.

**Results.** port_ab against the base (#354): 4,546 pictures, 0 differ.

## 9. A corpse's dissolve from the OAM: CD/3ED2's level packets into the image (2026-12-20)

**The ROM.** The death routine's level loop (CD/00C4-0109): `STZ $CCFE / STZ $CCFF`, then per level two `JSR CD/010A`
(CD/00CA, CD/00CD), the ship `JSR CD/3ED2` (CD/00D0-00F8: A = `$7E`, X = CE:F166[cmb] the mirror, Y = CE:F17C[cmb] the
VRAM word, `$53` = CE:F156[`$967C`,cmb] the bytes), `JSL CD/04AA`, `INC $CCFE`, 32 levels (`CMP #20`). One CD/010A call
(CD/0121-0197): `$CCFF += CE:EFEA[$CD01 & 7]` (CD/00A0 set `$CD01` = 7: step 0x17); v = `$CCFF`; the word mask
CE:F1C2[v & 7] (`$73`) and the row's byte offset `(v & 0x38) >> 2` (`$75`); for each tile of the corpse's runs
(CE:F192 + type * 8: word offset, tile count; the second run 4 on; type 2 in cmb 6 takes type 5's, CD/0113-011C) the
words at mirror + offset + `$75` (planes 0-1) and + `$10` (planes 2-3) ANDed with the mask, `$20` a tile. CD/3ED2
(CD/3ED2-3F8F) waits out a pending post (`$CA26`), then ships the region in packets -- `$CA2C` = min(left, `$1000` if
`$CE0F` else `$400`), `INC $CA26`, a frame until the NMI's DMA clears it, `$CA27` / `$CA2A` step by the packet -- one
an NMI. So VRAM's copy of an own tile of the corpse, once its packet of level L has gone, is the gathered tile ANDed
with the masks of calls 0 .. 2L+1; the neighbours' tiles in the region go out as their gathers left them (sec. 7's
group -2 note, battle_dissolve.md "Host drawing notes").

**The image.** Until now the port's OBJ VRAM image took the corpse's region only at the dissolve's end (group -2: the
own runs blanked), and the painter folded the levels into its own pixels (`dissolveStepShown` / `dissolvePktShown`).
Now the NMI head (battle.c, where it latches those two) hands the image each dissolving corpse's shipped state (hook
group -5) and fight_obj_vram.c battleObjDissolveLevels ANDs every own tile of the image with the masks of every call its
packet has shipped: levels `dissolveStepShown` whole, one more for the tiles of the first `dissolvePktShown` packets
(the tile's byte offset in the region / the packet size). The ANDs are cumulative, so the result does not depend on
what an upload put back in between: it is the gathered tile ANDed to the shipped level, as the mirror the ROM ships.
The painter reads the same image and dithers it again: the same masks, the same pixels.

**Measured.** tools/roly_dissolve_cmp.py `--oam` (new): scene 119's ambush with the image seeded (`CT_SEED_VRAM` =
roly_rider_battle.state), every picture from -2 to +45 around the kill, the port's picture against the rule's cartridge
in an 80 x 80 box around the corpse:

| build | pictures differing from the cartridge | corpse's pieces from the OAM / the painter's | painter vs entry px |
|---|---|---|---|
| before, default (dissolve on the painter) | 0 / 48 | 0 / 344 | -- |
| before, `CT_BATTLE_PIECES_OAMALL=1` | 31 / 48 (+12..+42, up to 628 px) | 344 / 0 | 248 pieces differ |
| after, default (dissolve from the OAM) | 0 / 48 | 344 / 0 | 0 |

The coarse count of the existing check (battle-roly-rider-dissolves-vs-oracle, the painter's fallback: a WRAM seed
with no image) is unchanged, and the OAM path gives the cartridge's count at every frame (+12 428, +20 324, +30 185,
+40 47, +42 16). A type-1 corpse ships a level in one `$400` packet; the corpses whose level takes several packets are
graded by field-picture-corpse-level-ships-in-packets (leg 137, type 3, four packets) and
field-picture-corpse-packets-follow-the-cells-names (leg 143, type 2 at cmb 6), which draw through the same image.

**The switch.** The dissolve class is drawn from the OAM (field_bpieces_oam.c painterOnly: only the status icon,
switched since, and the port's own hurt flash stay the painter's): a corpse's pieces land in `CtFrameObjs` like the others. tools/port_ab.py
(base against the branch over the attract, 4,546 pictures): 0 differ -- the attract's fights kill no enemy that
dissolves (`CT_BATTLE_DISSOLVETRACE` prints nothing over the run), so the attract cannot move here.

**The status icon: switched since (object_list_above_oam.md sec. 8.2).** As it stood: no recipe-made fight with an image draws one (GATO's Hypno Wave
draws none, sec. 8). The fixture that does is playthrough leg 119 (field-picture-status-icon-is-one-entry: the two rings
at f6600, OAM 12 / 21, name 1A8, from the cartridge's state with its VRAM): measure it there with
`CT_BATTLE_PIECES_OAMALL=1` and switch the class if the picture stays the cartridge's. That needs the route's states up
to leg 119, a replay of the route from power-on on this clone; not run with this change.

Pinned: battle-pieces-roly-dissolve-from-the-oam-vs-rule-cartridge.

## 10. The pieces name their art (2026-12-23, a mod's need: docs/DECOUPLING_PLAN.md, P6 step 7)

A combatant's cells are the field's: CC/FA45 uploads the 16x16 units of the figure's own field sheet. So each piece carries
`sheet` (0-6 the party, 0x100 + the enemy's id), `frame` and `unit`, and an art pack drawn for the field serves in fights.

* `frame` is the pose whose tiles the OBJ image holds (`g_bObjPoseUp`, written at the upload), not the pose the walk asks
  for: the two differ on the pictures between a pose's change and its upload.
* Check `field-sprite-ids-in-a-fight`: 1,889 figures of the party and 1,182 of enemies over the attract's Zombor fight, all
  equal to the unit they name. A corpse that dissolves carries no name: its pixels are not a unit's.
* The boot's pictures: the entries take the field's names; one off the picture is not recorded (the motion record holds 96
  sprites). The held picture of a lost fight keeps the owners and the names, wide too (`battleMotWiden`).
* `src/app/battle_hd.c` decides which figures take other art. Two colour maths on one pixel keep the ROM's art.
* Between the ROM's frames, a bracket or a number over a figure in a colour the figure also has is taken for the figure by the
  colours alone; with other art it is not, so there the art's picture is the better one (1-9 px on 18 of 800 pictures of the
  lost fight), and no check pins that case.
