# A field object's OBJ priority is PER UNIT — the anim drain's attr fill

User report 2026-10-09: *"erro de prioridade dos soldados no F5"* — the port's F5 capture
`build/ct_debug_022.state` (log: `scene frame 89587 loc 07B lead (194,272)`), the 600 A.D. Guardia
Castle soldiers' mess. The two soldiers seated with their backs to the camera at the right-hand table
were drawn whole, over the chair backs. On the cartridge only their helmets show above the chairs.

## 1. The objects

`python tools/ct.py script 123 --obj 17` (obj18 is the same at tile (15,16)):
```
0x04EE: 82 2B      LOADPCsprite spr=50
0x04F0: 8B 0D 10   SETCOORD tile(13,16)
0x04F3: 8E 12      SETPRIO/group 12
0x04F5: 0F         FACE up
```
Op 0x8E's FIXED arm (C0/4CB7-4CC8, field_sprite_prio_and_player_gate.md sec. 1): `$0C01 = b & 30` = **10**
(OBJ priority 1, the BOTTOM byte), `$0C00 = (b << 4) & 30` = **20** (OBJ priority 2, the TOP byte); group
`b & 0C` = 0. Both the port's WRAM (capture, `CT_DUMPWRAM_AT=1`) and the oracle's hold obj17/obj18
`$0C00/$0C01 = 20/10`, `$0F80 = 12` — the stored pair was right; the render was not.

## 2. The ROM: which byte each unit takes (bank C0, the anim drain's frame build)

The OAM attr of each unit (one 16x16 OBJ = one OBJ tile t) is `$0F81,X | $0D01,X | <priority byte>`, and
the priority byte is chosen PER UNIT:

| class ($1201 & 3 / the sprite's size) | routines | rule |
|---|---|---|
| 0 (4 units) | C0/CD47-CDBB (the `$7F4800` record), C0/CE77.. (`$7F4BC0`) | per unit: `LDA $7F4804,X` (the unit's Y offset, frame record +0x21+2t, stored at CCDA) / `CMP #E8` / `BCC` → `ORA $0C00,Y`; else `ORA $0C01,Y`. So an offset of **-24..-1 takes the BOTTOM byte**, every other offset (-128..-25 **and every non-negative one**) the TOP byte. |
| 1 (8 units) | C0/D0F0-D114, C0/D257-D27B, C0/D4C6.. | units 0-3 `ORA $0C00,Y`, units 4-7 `ORA $0C01,Y` |
| 2 (12 units) | C0/DA23-DA5C, C0/DCE2.., C0/DEE7-DF20, C0/E0E2.. | units 0-3 `$0C00`, units 4-11 `$0C01` |
| 3 (24 units) | C0/E4D1-E52F | `LDA #22` into all 24 attrs — a fixed OBJ priority 2; neither byte is read |

(Found with a byte scan of bank C0 for `19 00 0C` / `19 01 0C` — `ORA $0C00,Y` / `ORA $0C01,Y` — and
`9F 7F 4C 7F` for class 3's last attr; disassembled with `tools/romdis.py <addr> <len> 1 0`.)

Then mode 1's slot order (snes/ppu.c layersPerMode[1]: OBJ3, BG1.1, BG2.1, OBJ2, BG1.0, BG2.0, OBJ1, BG3.1,
OBJ0, BG3.0) puts an OBJ priority-1 pixel behind BG1/BG2 at either priority.

## 3. The oracle

Fixture: `saves/field_re/m81_frog_lake.state` with its `$7F:0000-01FF` page replaced by the capture's
(storyline 0F), then `CT_ORACLE_LOGICAL=1 ct.exe --teleport 123 12 16 1 --from <that> --frames 300 --out
saves/field_re/loc07B_soldiers_seated.state` (`scene=LOADED player=PLACED, 23 active, 22 placed`).
`--peek ... --btnscript "0:30"`, the `.oam` sidecar:

```
#36 184,111 tile 60 attr 21 (prio 2)   #37 168,111 62 21    obj18, units at yoff -32
#38 184,127 tile 64 attr 11 (prio 1)   #39 168,127 66 11    obj18, units at yoff -16
#40 152,111 tile 68 attr 21 (prio 2)   #41 136,111 6A 21    obj17
#42 152,127 tile 6C attr 11 (prio 1)   #43 136,127 6E 11    obj17
#28 128,143 tile 08 attr 3A (prio 3)   ... Crono (obj1, $0C00/$0C01 = 30/20): his unit 0 at yoff 0 takes
                                         the TOP byte (3) -- the non-negative arm of C0/CD4F
```
$0A80 (the anchor) = 0x8F = 143 for obj17/18. The picture: only the helmets over the chair backs.

## 4. What the port did, and the fix

`src/app/field.c drawSprite` knew two things: a boolean "front" (priority 3) per half, split by a PIXEL ROW 16
above the anchor; and, separately, the whole-object OCCLUDER (both nibbles of the op-0x8E byte < 2) stencilled
back to the map. An object with only ONE half below priority 2 — `8E 12` — fell in neither: its priority-1
units were drawn as priority 2, over the chairs (BG priority 0, so the foreground pass did not cover them).

Fix (one mechanism, every scene):
* `src/render/scene.c CtComposeSpriteHalves`: the compose also returns, per opaque pixel, its unit's byte — the
  table in sec. 2 (class 0 by `oy >= 0xE8`, classes 1/2 by index, class 3 fixed 2).
* `drawSprite` takes the two bytes' priorities (`$0C00 >> 4`, `$0C01 >> 4`); per pixel `p` = its unit's:
  `p < 2` and BG1/BG2 not windowed off → stencilled back to the map (the occluder's own rule, now per unit);
  otherwise plotted, and `front` = `p == 3` for the pixel that wins (no longer a set-only latch, so a priority-2
  unit drawn over a priority-3 one goes back behind the foreground).
* The lead and every NPC pass the map as the stencil source; the whole-object occluder list (`sten[i]`) now
  reads the stored pair (both bytes < 0x20, class ≠ 3) instead of the op-0x8E byte, as the drain does.

## 5. Validation

* `tools/frame_region_cmp.py saves/field_re/loc07B_soldiers_seated.state 2 2 0 0 256 224 -- --assets
  ct_assets.dat --scene 123 --loadwram saves/field_re/loc07B_soldiers_seated.lakewram` →
  **57344 / 57344 identical**; main (1b28fed) differs in 388 px, all in the two soldiers' lower units
  (x 144-191, y 127-142). Check `field-obj-unit-priority-seated-soldiers-vs-oracle` (two mutations: the
  per-unit stencil off; every class-0 unit on the top byte).
* The user's capture (`Belthasar --scene 123 --loadstate ct_debug_022.state`): the soldiers' region against
  the oracle frame is identical (the only differing pixels are Crono, who stands 6 px apart in the two runs).
* `regress.py --quick`: 564 pass, 0 fail (5 skips = missing fixtures, unrelated).

## 6. The three unchecked cases (2026-12-12, docs/ROADMAP.md F10)

**(a) The stencil asks the level map.** `spritePixels`' stencil no longer assumes BG1 or BG2 is opaque under a
priority-0/1 pixel: it reads the bake's level map (`CtFieldSceneObjLevels`, `BG_OBJ_LVL`: the lowest OBJ priority
that wins the pixel, 0 = no BG pixel) and the sprite's pixel shows where the level is at or below its priority.
The map is the one of the screen OBJ is on -- the SUB screen's when OBJ is on the sub screen alone
(`g_objSubOn && !g_objSubBoth`, the fight's rule already, battle_sprite_zorder.md), else the main screen's.
The Cathedral (loc 081) is the scene that tells them apart: its carpet is a sub-screen pixel (the main level
there is 0) and OBJ lives on the sub screen alone, so the four flame objects that wait at priority 0 are hidden
by the SUB screen's BG1. Measured from `saves/field_re/m81_nuns_lake.state` (port f12 = cartridge f14): the sub
map 57344 / 57344 px; the main map shows the four flames, 1193 px wrong. Check
`field-obj-stencil-asks-the-objs-own-screen-vs-cartridge`.
Reach: with the right screen's map the rule changes no pixel in any of the 50 `.lakewram` seeds (90 frames
each) nor in the first 240 frames of the 512 scenes from their own load -- no priority-0/1 unit over a pixel
with no BG above it was met. The rule there is the PPU's fixed order (sec. 2), not a measurement.

**(b) Class-0 units off the 16 grid.** `saves/field_re/catedral_user.state`, obj9 (`$0C00/$0C01` = 30/20): its
units' Y offsets are -31, -31, -15, -15 and the cartridge's record attrs (`$7F:4807 + $1700,X + 8k`) are
31 31 21 21 -- -31 (E1 < E8) the top byte, -15 the bottom one, C0/CD4F as listed. The port's OAM mirror
(`$0700-$08FF`, what the field draws from) is the cartridge's byte for byte: `tools/oam_mirror_cmp.py`, check
`field-obj-unit-priority-off-grid-units-vs-cartridge-oam` (mutation: `CMP #E8` -> E0). The mirror is also
512 / 512 identical on all 20 seed pairs that have a cartridge state (classes 0, 1, 2 and 3 on them; ten with
a class-0 object whose two bytes differ). Not met: an offset in -28..-17.

**(c) Class 3 on the cartridge.** `saves/field_re/s236_lever.state` (loc 0EC), obj30, class 3: its 24 records at
`$7F:4BC7 + $1700,X + 8k` carry attrs 22 / 2A -- OBJ priority 2 -- and the mirror is the cartridge's. Its
`$0C00/$0C01` are 20/20, so this object does not separate "fixed" from "read"; the listing (C0/E4D1 `LDA #22`,
no `ORA $0C00,Y`) does. No check: the object is off screen in that state and its store runs at the object's
load, before the seed (two mutations tried, both survived).

## 7. Given back: the pixel is the map's to the colour math too (issue #430)

**The rule.** The PPU settles OBJ against OBJ first, by OAM index alone: the lowest index with an opaque pixel is the
line's OBJ pixel (snes/ppu.c `ppu_evaluateSprites`), whatever its priority. That one pixel then meets the BGs by its own
priority (`ppu_getPixel`). So a priority-0/1 sprite over a priority-2/3 one, with a BG1 / BG2 tile over it, leaves the
BACKGROUND's pixel on screen, and the colour math takes it by the background layer's CGADSUB bit.

**What the port did.** `spritePixels` (src/app/field_sprite.c) painted the map back and cleared `front`, but left the hidden
sprite's palette in `g_bObjPalMask`, which `fieldColWindowApply` (src/app/field_window.c) reads as "a sprite is on top here".
It now writes FF, as the foreground pass does for the pixels it paints back. That pass already cleaned the pixels under a
priority-1 tile, so only those under a priority-0 tile were wrong.

**When it shows.** The colour pass must be on, and the map's math must differ from the hidden sprite's: a fixed colour on
the map (CGADSUB 01-07 and a COLDATA that is not black) with CGADSUB bit 4 clear or a hidden palette of 0-3, or palettes
4-7 with bit 4 over a pixel the sub screen covers (added twice). With `CGADSUB` 17 and a hidden palette of 5 or 6 the two
sums are the same, and nothing shows.

**Has a room shown it? No.** Counted with a throwaway build: each frame, the given-back pixels under a priority-0 tile
whose last sprite had been drawn there ("overlaps"), and how many of them still carried a palette in the mask (only while
the colour pass is on).

| run | frames | overlaps (px, frames) | palette left in the mask |
|---|---|---|---|
| 512 scenes from their own load, 500 frames each | 248,573 | 257,933 px, 1,006 frames | 0 |
| the same on the story page of `lavos_1d3_wait` | 247,813 | 397,000 px, 1,000 frames | 0 |
| the same on the story page of `pre_scene_19f` | 249,119 | 397,000 px, 1,000 frames | 0 |
| 59 `.lakewram` seeds, 3000 frames each at most | 163,429 | 170,776 px, 643 frames | 0 |
| the attract demo | 12,165 | 0 | 0 |
| a new game, nobody at the pad | 7,405 | 282,434 px, 1,057 frames | 0 |

(504 of the 512 scenes reach the field's sprite pass in that time; the other eight do not.) The overlaps are in locs 002 (someone in
the bed), 00C (the inn's night), 081 (the Cathedral), 0E3, 14F and 19C. None has a colour pass on while they are there.
Locs 055 and 06B, the rooms the issue names first, had no overlap in these runs.

The playthrough's legs were not counted: their states are the cartridge's play from power-on (4.9 million frames).

**Measured, forced.** `saves/field_re/inn_sleep_10f` (loc 10F, then the night in loc 00C: palettes 5 and 6 under the bed's
sheet; the room's CGADSUB is 03), with COLDATA's shadows `$0121 / $0122` = 9F written on both sides at frame 340. The
rule's cartridge against the port, whole picture: 239 / 261 / 263 / 147 px differed at the cartridge's f346 / f352 / f364 /
f376; 0 on all four now. `tools/given_back_pixel_cmp.py`, check
`field-sprite-given-back-to-the-map-takes-its-math-vs-cartridge` (mutation: the line taken out). The double sum
(palettes 4-7 over the sub screen) follows from the same rule and was not forced.

## Open questions

* A priority-0/1 unit over a pixel with no BG above it: not met in any state or scene start (6a).
* A class-0 unit at a Y offset of -28..-17 with two different bytes: not met (6b).
* A class-3 object whose `$0C00/$0C01` differ from 20: not met (6c).
