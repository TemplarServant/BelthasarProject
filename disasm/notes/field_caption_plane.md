# The caption plane -- the endings' staff roll on BG3 through WRAM

2026-10-08. The VM side (ops 0x29 0x2A 0x2B 0x2C 0x2F 0x32, room_caption.c `CtVmCaptionFamily`) came with the op-gap census
(live_vm_op_gaps.md). This dossier is their CONSUMERS: the main loop's C0/274D, the field NMI's `$46` arms, the load's
BG3 register bytes, and what the PPU draws. All addresses are bank C0 unless written otherwise; the field runs with
D = $0100, so DP `$54` = `$0154`, `$46` = `$0146`, `$D9` = `$01D9`.

## 1. The producers (ops, already ported)

| op | handler | effect |
|---|---|---|
| 0x29 xx | 3E84 | `$1D35`/`$1D36` \|= 04, `$1D39`/`$1D3A` = 0; C0/6E27: font `$FD:0000` -> `$7F:5080` (C3/0557), DMA `$0400` bytes to VRAM `$5000` at once (C0/2DC8); C0/75A0; `$0BE9` = 1 (xx bit 7 clear) / 2 (set); `$0BE1` = the start of record xx & 7F of `$FD:A000` |
| 0x2A / 0x2B / 0x32 | 3ED6 / 3EDE / 3EE2 | `TSB $54` with 04 / 08 / 10, CLC (the visit ends) |
| 0x2C a b | 3EE6 | `$1D3F`/`$1D40`/`$1D92` = 0, `$1D8F` = a*8, `$1D91` = b*8 (BG3's step counters) |
| 0x2F c r | 3F12 | `$0BE3` = c (column), `$0BE4` = r (row) |

`$FD:A000` is ASCII, records ended by a byte with bit 7 set, lines by `/`: record 0 `PRODUCER//KAZUHIKO AOKI`, 1
`DIRECTOR//TAKASHI TOKITA/...`, ... 37 `THE END`, 38 `B.C.650000000` (dis: `python` walk of the ROM, sec. 7).

## 2. C0/274D -- the main loop's C0/00B4 leg

```
274D LDA $54 / BIT #1C / BNE 277E          ; none of 2/3/4:
2753 BIT #20 / BNE 2758 / RTS              ;   bit 5 -> 2758 (sec. 8)
277E BIT #10 / BNE 278F                    ; a line first: the clears wait for a frame without one
2782 AND #0C / ASL / TSB $46               ; bit 2 -> $46 bit 3, bit 3 -> $46 bit 4
2787 JSR C0/75A0 / LDA #0C / TRB $54 / RTS
278F REP #20 / PHB / LDX #0000 / LDY #D800 / LDA #001F / MVN $7E,$D2     ; $D2:0000 x $20 -> $7E:D800
279E LDX #0000 / LDA #001F / MVN $7E,$D2 / PLB / SEP #20               ; again, Y running on: D800-D83F zeroed
27AA LDX #D800 / STX $2181 / LDA #00 / STA $2183                      ; WMADD = $7E:D800 (hardware registers)
27B5 LDX $0BE1
27B8 LDA $FDA000,X / BMI 27E0 / CMP #2F / BEQ 27EB
27C2 CMP #2E -> #1B ; CMP #20 -> #00 ; else SEC / SBC #40
27D5 STA $2180 / LDA #2C / STA $2180 / INX / BRA 27B8                 ; tile, attribute 2C (palette 3, priority 1)
27E0 LDA #10 / TRB $54 / JSR 27EB / INC $0BE4 / RTS                   ; the record's end
27EB INX / STX $0BE1 / LDA $0BE3 / REP #20 / AND #001F / STA $D9
27F9 LDA $0BE4 / AND #003F / ASL x5 / CLC / ADC $D9 / CLC / ADC #7000 / STA $0BE5    ; VRAM word
280E LDA #0040 / SEC / SBC $D9 / SEC / SBC $D9 / STA $0BE7                 ; bytes from the column to the row's end
281A SEP #20 / INC $0BE4 / LDA #20 / TSB $46 / RTS
```

`/` returns through 27EB's RTS with bit 4 still set, so the next line is written on the next frame: one line a frame.
`$D2:0000-001F` is thirty-two zero bytes.

C0/75A0: `MVN $7E,$D2` of `$20` from `$D2:0000` into `$7E:C800`, then six `MVN $7E,$7E` doubling it (`$1F $3F $7F $FF
$1FF $3FF`): `$C800-$CFFF` zero.

## 3. The field NMI's arms (C0/EAD1)

After `CMP #01..#04` (op 0xE5's styles):
```
EB46 BIT #08 / BEQ / JSR C0/7F5D / LDA #08 / TRB $46 / JSL FD:C1EE / STZ $52 / BRL EC15
EB5A BIT #10 / BEQ / JSR C0/7F58 / LDA #10 / TRB $46 / JSL FD:C1EE / STZ $52 / BRL EC15
EB6E BIT #20 / BEQ / JSR C0/EC77 / LDA #20 / TRB $46            ; then into EB79 (the NMI's ordinary work)
7F58 LDX #7400 / BRA 7F60 ; 7F5D LDX #7000 ; 7F60 STX $48 ; 7F62 $4E = $0800, $4A = 01, $4B = $C800/$7E, BRL 2DC8
EC77 $2116 = $0BE5, $2115 = 80, DMA 7: $4370 = 01, $4371 = 18, A1 = $7E:D800, DAS = $0BE7, $420B = 80
```
One arm an NMI; 08 and 10 skip C0/EB79-EC13 (no CGRAM, OAM, text line, VRAM queue -- ct_vm.c `CtFieldNmiTilemapArm`).

## 4. The load and the PPU

C0/0A50 (the entry tilemap fill) `0A73-0A93`: `$1D7C/$1D7E/$1D80/$1D82` = `$6000/$6800/$7000/$7800`, `$1D84/$1D85/$1D86`
= 01 (64x32); BG3 is built from the map only when `$0BCA & 1` and `$01BB == 0` (0ACC-0AD6), one half (7F62) or both
(7F77, `$1D35` bit 2); `0AF6 LDA $0BE9 / BEQ / STA $1D86` -- op 0x29's size (1 = 64x32, 2 = 32x64). C0/0A50 runs after
fn0 and obj0's slot 1 (C0/286C's second JSR). FD/C0D7 (`0A5D JSL`) sets `$2105` = 09 (mode 1, BG3 priority), `$210B`
= 11, `$210C` = 05 (BG3 characters at `$5000`). FD/C124 (C0/0B28, C0/286C's tail, no script in between) writes the
HDMA records: `C13F-C147 $7F:14F2 = $1D81 | $1D86` (channel 0's BG3SC) and `C1AD-C1B8 $7F:1520 = $0BD7`, `$1521 =
$0BD8` (channel 4's TM / TS).

## 5. Measured (the rule's cartridge, CT_ORACLE_LOGICAL=1)

Captures: `--teleport 91 8 8 0 --from saves/field_re/s19_power_tab.state --frames 200` (scene 05B) ->
build/_caption/s5b_tp.state; + 2280 frames -> saves/field_re/s5b_roll_f2280.state (tools/caption_plane_cmp.py makes it,
byte-identical).

- 05B from the teleport (`--monitor 0154,0146,0BE1 --writer`): `$0154` 04 at f103 (C0:3EDA), 00 + `$46` 08 at f104
  (C0:278E / 2787), `$46` 00 at f105 (C0:EB51); 08 / 10 at f107-109 (EB65); line request 10 at f123; `$0BE1` 09 / 0A
  / 18 at f124-126 (record 0: `PRODUCER`, the empty line, `KAZUHIKO AOKI`), `$0BE4` 0E 0F 10 12; `$46` 20 (C0:2823),
  `$0154` 00 at f126 (C0:27E4), `$46` 00 at f127 (C0:EB79).
- `--ppuregs` f200: mode 1, BG3 map `$7000` 32x64 (`higher=1`), chars `$5000`, TM 14 (`--hdma`: TM=14, bg3prio=1).
  VRAM row 0E from column 0B: `2C10 2C12 2C0F 2C04 2C15 2C03 2C05 2C12` (PRODUCER); a space is `2C00`.
- 05C's load (from s5b_roll_f2280): `$0100` = 5C at f30 (C0:3B89), `$0BD7` 10 (C0:A459) then 14 at f44 (C0:67E0 --
  slot 1 `4A D7 0B 7E 14`), `$7F:1520` = 14 at f47 (FD:C1B1). From s5b_tp: `$1D35` 0404 (C0:3E8D) f2311, `$0BE9` = 2
  f2312, `$1D86` = 01 (C0:0A96) f2324, = 02 (C0:0AFE) f2326. `$0154` = 0C -> `$46` = 18 at f64, 10 at f65 (EB51), 00
  at f66 (EB65): one arm an NMI.

## 6. The port

- room_caption.c `CtVmCaption274D` (the leg, bits 2/3/4 + 27EB), `CtVmCaptionNmi` (EB46-EB77), `vmFill75A0` (shared with op
  0x29), `g_ctVramSink` (a DMA into the host's VRAM image; NULL for the sweeps and `--vm`; muted during
  `CtVmResolveActors`, a probe on its own copy of memory). Op 0x29 now sends its font DMA through it.
- ct_vm_tick.c `CtSceneTick`: the NMI arm at the frame boundary beside the style's `STZ $46`; the 274D leg after C0/21E1.
- field.c: `fieldVramSink` (into `g_fieldVram`; an upload over BG3's tilemap `$1D80..+$800` sets `g_bg3Plane`),
  `fieldEntryTilemapFill` (0A73-0A93, 0AF6, FD/C124's `$14F2` / `$1520` / `$1521`; a BG3 build from the map clears
  the plane), the NMI block (style 4 clears it; `CtFieldSceneSetVramLayers` leaves BG3 out of the bake while it
  holds), and `fieldBg3PlaneRow` -- BG3 from the VRAM image at the bake's BG3 scroll (camx + o3x), priority-0 cells
  where the bake left the backdrop, priority-1 cells after the sprites (mode 1 + BG3 priority), gated on TM
  `$7F:1520` bit 2.
- scene.c `CtFieldSceneSetVramLayers`, `CtFieldSceneScreenLayers`.

tools/caption_plane_cmp.py (check `field-caption-plane-staff-roll-vs-rule-cartridge`): 05C 461/461 frames identical
(204 with captions), 05D 789/789 (312) (port f560-f1348, to its exit; sec. 9) -- at d = +2 / +7 until 2026-10-09, at d = 0
under the rule's RDNMI (sec. 7). Mutations: no 274D leg, palette 2, the plane never
flagged -- all killed.

## 7. Open

- **The E1 exit's offset (CPU-timing class).** The roll's exits are `E1` (C0/3B4B): `3B71 LDA $4210 / BPL 3B71` spins on
  the NMI flag, which the field NMI's own `$4210` read races, then C0/0B4E (four stores) and `$0100` at 3B89. The rule's
  cartridge spends 6 frames there leaving 05C (obj1's E1 visit at f549, `$0100` = 5D at f555, `$1002` frozen 0404
  f549-555) and 2 more than the port leaving 05B; the port reboots on the next vblank. So 05C runs 2 frames and 05D 7
  frames ahead of the cartridge. Not a caption question. 2026-10-08, the user delegated the ruling; CLOSED 2026-10-09: the
  rule decides the race for the poll (the vblank that rises while the spin waits is seen; the default, `CT_ORACLE_RDNMI=0`
  measures without), the store lands one frame after the visit on both sides (05B f27 -> f28, 05C f547 -> f548) and both
  scenes grade at d = 0 (oracle_rdnmi_rule.md sec. 2; its first version, the store in the visit's own frame, read -1 / -2).
- **05D's missing NPC** -- closed: sprite 186 was not in the dat (sec. 9).
- **C0/2758 (`$54` bit 5)** -- ported (sec. 8).
- **Not exercised by a capture:** the 64x32 size (`$0BE9` = 1, operand bit 7 clear: scenes 002, 00C, 024 ...), rows
  >= 32, a scrolled BG3 (`2C a b`, `E6` -- scene 002's obj17 fn3 alternates `E6 10 / E6 00`), the plane in scene 002 over
  a location's own BG3 (its fn0 `29 02` without `2A/2B`: the lines land on the map's tilemap).
- **A sprite under a letter, with BG3 alone on the main screen** -- closed 2026-12-24 (sec. 10, the last point).
- **One flag for two halves.** A map build through C0/7F62 rewrites only `$7000`; the port drops the plane for both.
- **A seed has no VRAM.** A state taken mid-roll seeds the port without the plane (the first frames of the check are the
  seed's); the check starts after the port's own load.

## 8. C0/2758 -- a chest's box closed by the camera (`$54` bit 5)

2026-10-08. Reached only when none of `$54` bits 2/3/4 is set (274F `BIT #1C` first). M8 (the main loop's `SEP #20`):
```
2758 LDA $1D0A / LSR / CMP $5D / BCS 2779     ; the camera's left column >= the chest's column -> close
2760 LDA $1D0C / LSR / CMP $5D / BCC 2779     ; its right column < the chest's                -> close
2768 LDA $1D0E / LSR / CMP $5E / BCS 2779     ; top row >= the chest's row                    -> close
2770 LDA $1D10 / LSR / CMP $5E / BCC 2779     ; bottom row < the chest's                      -> close
2778 RTS
2779 LDA #0D / STA $29 / RTS                  ; the box machine's CLOSE state: C0/2032 from the next frame
```
The point is closed on the edge: a chest in the camera's first column or row counts as outside (`BCS`).

- **The only setter of bit 5** in bank C0 is the treasure probe's C0/1F1C `LDA #20 / TSB $54` (byte scan `A9 20 04 54`:
  one hit); its clearers are C0/2051 (the close ramp's end, 204D) and op 0xBB's family C0/35A0 / 35E7 / 362E / 36A3
  (`A9 20 14 54`). **The only writer of `$5D`** is C0/1E52 `LDX $DB / STX $5D` (`86 5D`: one hit; the oracle's
  `--writer` names C0:1E54), the chest's tile `(ty << 8) | tx`, written only when the chest was closed (an empty chest
  takes 1E44 -> 1E8D and leaves `$5D` alone -- and still sets bit 5 at 1F1C, so the arm then tests the PREVIOUS chest's
  tile).
- The chest's box does not hold the lead: he walks with it on screen (state 7), and it goes when the chest leaves the view.

MEASURED, the rule's cartridge: `saves/field_re/s49_chest_walk.state` (`--teleport 49 12 38 0 --from
saves/field_re/s19_power_tab.state --frames 120`: loc 031, the tile below the chest (12,37), facing it), drive A f10,
Down f34, Right f134, Down f534, `--monitor 0129:1,0154:1,0127:1,015D:2,1D0A:8 --diff --writer`:

| f | event |
|---|---|
| 11 | `$015D` = 0C25 (C0:1E54), `$0154` = 20 (C0:1F20), `$0129` = 02 |
| 25 / 51 | `$0129` = 06 (C0:2049) / 07 (C0:21DC) -- the lead walks from f34 with the box up |
| 280 | `$1D0E` = 4A (C0:94C3): the top row 25 = the chest's; `$0129` = 0D (C0:277D) the same frame |
| 281-290 | `$0127` 24 .. 00 (C0:2044), `$0129` = 0D rewritten every frame by the arm |
| 291 | `$0129` = 00 (C0:204F), `$0154` = 00 (C0:2055) |

(A first try in loc 01A, the chest (30,37) of field-chest-opens-item, could not reach the arm: the room's camera never
leaves the chest.)

The port: `$015D/$015E` lived in field.c's collision RAM (`g_collRam`), not in the scene's WRAM page the main loop's legs
run on, and the arm did not exist -- the box stood in state 7 until A. Now the probe writes them into the scene page
(C0/16DC's metatile bump reads them there), and room_caption.c `CtVmCaption274D` runs the arm in the C0/00B4 slot, after the box
machine (C0/00AD) and the camera, so its `$29 = 0D` is ramped from the next frame by the same machine as an A press.
Port: 0D at f281, 00 at f292 -- the cartridge's frames + 1, the same +1 as every earlier edge of the box (02 / 05 / 06
at f12 / 15 / 26), the key alignment (memory ct-frame-alignment-p2).

Check `field-chest-box-closed-by-camera-vs-rule-cartridge` (tools/chest_box_close_cmp.py): the two `$0129` timelines and
the whole picture f1-320 at P + 2, residuals pinned. Mutations: the store dropped, the 2753 branch dropped, the tile back
in the collision RAM -- all killed.

Residuals of the same run, not this arm (OPEN):
- the chest box's typewriter: state 7 at port f55 against the cartridge's f51 + 1 (3 frames late) and the open ramp's
  picture f12-24 -- the cartridge draws this box with C2/0003, the port with the field's textbox;
- the close ramp's picture f281-288: the cartridge squeezes the text with the window, the port clips it (the same
  residual the power-tab check pins on an A-press close, f166-169);
- f203-244: the camera X one pixel apart while the lead stands against a wall (the cartridge's `$1D93` holds 02 from
  f203 to f245); from f246 Marle's follower sprite differs (~286 px).

## 9. 05D's NPCs -- sprite 186 was not in the dat (closed 2026-10-08)

Up to 2026-10-08 the check graded 05D only to port f905: from f906 the port lacked one NPC the cartridge draws, 404 px
at x 80-95 / y 79-110, every frame after. It is obj6. Scene 05D (script 151) loads every one of its ten NPCs hidden at
init -- obj6 fn0 `82 B3 / 8B 05 06 / 91` -- and obj1's fn1 shows them in groups with its captions (`7C 04..0A`, then
`2F 0F 0C / 32 / 7C 0C / 7C 0E` for obj6 and obj7, ...).

- The cartridge at c919 (port f910 + 2 + 7): obj6 `$110D` = B3, active like obj7; OAM 32-35 at (88,79) (72,79) (88,95)
  (72,95), tiles 88 8A 8C 8E, attribute 21 -- obj6's 16x32 at its foot (5,6) = (88,111).
- The port: `CT_DRAWDBG` draws obj6 every frame from f896 (`spr=186 af=1 at(88,111)`), but `CT_SPRITEPROBE=186,<f>`
  reads `blob=0 ok=-1` for every frame: the asset had no sprite 186, so the compositor drew nothing.

The cause is the extractor, not the engine. assets/extract_assets.py `build` gathers the sprites to pack from each
scene's visible init actors, then sweeps that scene's script for the loads `80/81 xx` (xx), `82 xx` (xx + 7), `83 xx`
(xx + 256) -- but it skipped the sweep for a scene with no visible init actor (`if not scene_sprites: continue`). 05D has
none, and 186 (B3 + 7) is used by no other scene. With the early-out removed, every scene is swept: the dat gains
sprites 45, 99, 186, 373, 399, 432, 433, 434, 455, 463, 468, 505, 506 (+ the animation records of the >= 256 ones), and
14 already-packed sprites gain the static frames (`AC xx`) of the scenes that load them hidden; no entry is removed and
no other byte changes. ct_assets.dat sha256 ad1e2e... -> 10fb32e5....

Measured after (tools/caption_plane_cmp.py at d = +7): port f880-f1400 all identical (521/521); the graded 05D segment
f560-f1348 789/789. obj6's box (x 80-95, y 79-110) is black on both sides through f905 and lit from f906, though
`CT_DRAWDBG` lists obj6 from f896 (obj7 from f900); what keeps it dark those ten frames was not traced -- the two sides
agree pixel for pixel there.

## 10. Credits over a lit rectangle: BG3 alone on the main screen (scene 057, closed 2026-12-22)

Scene 057 (87, an ending's credits; `29 85`) draws its map and its people through the colour math alone. The writers
(`ct.exe --monitor 0BD7:1,0BD8:1,0BDB:1,0BDE:1,0BE0:1 --writer` across the load and the first frames):

| register | shadow | value | written by |
|---|---|---|---|
| TM `$212C` | `$0BD7` | 04, BG3 | the load, C0/A426 |
| TS `$212D` | `$0BD8` | 13, BG1 BG2 OBJ | the load, C0/A449 |
| CGADSUB `$2131` | `$0BE0` | 24, add, on BG3 and the backdrop | the load, C0/A412 |
| WOBJSEL `$2125` | `$0BDB` | 20, window 1 is the colour window | C0/2443 (C0/21E1's entry 6, field_quad_window.md sec. 2) |
| CGWSEL `$2130` | `$0BDE` | 12, the sum takes the sub screen, inside the window alone | C0/2448 (the same) |

The rectangle is C3/0EFA's table on HDMA channel 5 (`--hdma` at frame 300 of the teleported state: WH0 / WH1 = 55 / 200 on
lines 28-90, 1 / 0 on the others). Three things follow, and the port had each wrong:

- **A letter is BG3, on the main screen, so it always shows:** alone outside the rectangle, plus the sub pixel inside it.
  Its palette there is 6BBD, not white, so the sum shows. The port drew the letters and then ran the window's pass, which
  took their pixels for the map's and restored the map (fieldColWindowApply). They now carry FIELD_COL_CAPTION: main layer
  BG3, already drawn.
- **A sprite of the sub screen shows only through the sum:** outside the rectangle the pixel is the main screen's, here
  black. The port kept the sprite. The same holds for a sprite under a BG pixel on both screens (g_objSubDone): in scene 0F6
  (TM 17, TS 13: a snow storm on BG3 over the map and the people), with `FF 97`'s circle poked open on the lead, outside it
  the storm alone shows. `caption_plane_cmp.py 0F6`: 61 of 61 frames; 98 to 407 px off without that half, by how much of him
  the circle leaves out.
- **The upload and the picture are the same vblank's.** The main loop's C0/274D leaves the job in `$46`, and the next NMI
  uploads it (C0/EB46-EB77) before the picture it starts, which is also the first to show that pass's camera (every arm runs
  FD/C1EE). The pass's OAM comes with a line only (bit 20, which falls into C0/EB79), not with a clear (sec. 11). The
  port ran the upload at the head of its next tick, after drawing: every letter and every clear came one frame late beside
  the rest. In 05B-05D the lines are written while the screen is black, so nothing showed it. The compose now runs the
  arm on the job it finds in `$46`, as it already did for style 4's map (C0/EB2F).

- **A letter over a sprite takes the sprite as its sub pixel** (2026-12-24). With OBJ on the sub screen the sub pixel under a letter
  is the sprite's, not the map's behind it. In ending K (`ending_rooms_cmp.py k`) 057's people stand under the letters. The port
  keeps the picture the letters cover (`g_capUnder`) and adds that colour (`FIELD_COL_CAPTION_OBJ`).

Measured: both sides leave 05B by its own exit with the location byte changed (`E1 5C 00 08 08` -> `E1 57 ..`), so the port
loads the scene itself. Port f9-f2300 against the cartridge's f+2, at that one alignment: 2,292 of 2,292 pictures identical, eleven
screens of credits coming and going, the camera's scroll and the scene's people included. The first eight frames are the
seed's, which has no VRAM. `python tools/caption_plane_cmp.py 057`, check
`field-caption-under-the-colour-window-vs-rule-cartridge`.

The frames between (a mod, src/mods/fieldnative.c) had the second point wrong too: they added the sub screen outside the
rectangle, so with the mod on the whole map lit up between two right frames (1,297 of 1,300 frames differed at rest).
They now follow the same rule: `native_fx_check.py lit`, 0 of 800 differ. With people under the letters (2026-12-24): `people`, 0 of 2000.

## 11. A clear shows the sprites of the frame before (closed 2026-12-23)

The NMI that takes a clear or a style from `$46` leaves by `BRL C0/EC15` (EB57, EB6B; the styles 1-4: EADC-EB43), past
C0/EB86-EB8C: no CGRAM (712E), **no OAM (C0/ECA3) and no OBJ tiles (C0/B1B2)**. The picture it starts has the upload, the
pass's camera, windows and brightness (FD/C1EE and C0/EC15 run on every arm) and the sprites the NMI before it shipped. A
line (bit 20) falls into C0/EB79 and ships everything. The port drew the pass's own sprites on every frame.

The cartridge (05B's exit with the location byte changed; the PPU's OAM and VRAM beside the WRAM, `peekshots` sidecars): c is
the cartridge's frame, port f = c - 2.

| scene, frame | `$46` | the mirror `$0700` against the OAM | `$09A0` | the port before, px off | now |
|---|---|---|---|---|---|
| 0FC f389 | 08 | 4 bytes, not shipped | 00 | 131 | 0 |
| 0FC f393 | 10 | 8 | 00 | 168 | 0 |
| 02C f1109 | 10 | 8 | 01: tiles queued, not sent | 510 | 0 |
| 02C f1397 | 08 | 4 | 00 | 438 | 0 |
| 0F0 f1036 | 08 | 4 | 00 | 350 | 0 |
| 0F0 f1104 | 10 | 4 | 00 | 589 | 0 |
| 056 f2108 | 08 | 0 | 01 | 120 (the tiles alone) | 0 |

- **The tiles.** C0/B1B2 also clears `$09A0`, so on an arm the queue stays, C0/CA76 finds it full and skips its pass, and
  the NMI after sends it (02C c1112: 432 bytes of OBJ VRAM). The port's `$09A0` already waited, frame for frame (ct_vm.c,
  the flush at the tick's head); its sprites did not, because they read the image *plus the queue* (field_sprite.c
  `fieldFrameObjsFill`). Now the whole part -- entries, tiles, colours -- is the last one shipped (`g_fieldObjs`,
  field_nmi.c `fieldNmiObjs`): one rule for the three, as the PPU has it.
- **The first frame of a location, a fight's return, a menu's: no job is pending there.** C0/0BE2 `STZ $46` on every load,
  and C0/28A4 `JSR C0/EC60` then ships the OAM C0/B0E6 built before the main loop's first C0/274D. A fight waits at C0/18A4
  on the way in, and C0/0283 and 18CA take five NMIs on the way back, with `$46` = 0. So the sprites kept are never another
  scene's. An entry by op DF (no ramp: `$1E`) does arm on the main loop's first pass when fn0 asked for the clears (0F0:
  `$54` = 0C under the load, `$46` = 18 at c80, the arm at c81): it keeps what 28A4 shipped at c80, and so does the port
  (`fieldNmiObjsLoad`). The screen is black (`$19` = 0) on the first arm of each of the 20 scenes entered this way.
- **The styles of op 0xE5** (and C0/260E, 264F): the frames that set `$46` run C0/00DE only, after C0/1797's ordinary NMI,
  so the mirror is what is already on the screen and nothing changes. Measured: 0EC's lever (12 frames, styles 3 2 1),
  002's curtain (f21-23, and 4 at f34), 01B f126-128, 1EE f178 (style 1): the OAM is the mirror byte for byte, the picture
  the port's.
- **Census:** the 36 scenes with op 2A or 2B, each entered by 05B's exit, 3,000 frames: 200 arms in 21 locations, 104 with
  the screen lit; on 14 (02C 02E 056 0F0 0FC) an entry on the screen or its tiles had changed. The camera stepped on none.
  The 116 scenes with an E5, 700 frames: 16 style arms, none with a change.
- **The mods** take an object's place from the pass, so they are kept with the ROM's sprites on such a frame: the
  widescreen's sides and the extra lines draw their last lists (02C f825: a figure beside the view stepped 6 px alone; 0FC
  f124: one across the view's last line was torn, 270 px), and the frames between take the owners' places from the kept
  entries (02C f1398 put back: 7 px off, 445 with the pass's places). The figures drawn again (hdart) read the kept part
  only: 02C, 056 and 0FC, 4,243 pictures at 2x, none differs.
- F9 onto such a frame shows the snapshot's own sprites (its mirror), not those from before the key; what the mods place is taken
  from the restored pass on the first picture (`objsRestored`), held frame or not. (The extra lines' own playback is no part of a
  snapshot: after F9 a figure there may show another step of its animation, on any frame.)

Checks: `field-sprites-on-a-caption-clear-vs-rule-cartridge` (`caption_plane_cmp.py held`), `field-mods-on-a-caption-clear`
(`held-mods`), `field-sprite-under-bg3-by-the-colour-window-vs-rule-cartridge` (`0F6`).

## The walk's frozen 42 frames: a sound upload inside the event pass (2026-10-18, ROADMAP F14 closed)

The same walk (saves/field_re/s49_chest_walk.state, Right held from f134): at f202 the lead reaches the wall at $1802 = 1390.
At f203 the main loop runs C0/881E -- the camera steps a pixel ($1D87 71 -> 72, $1D93 01 -> 02) -- and then a script's
`JSL C7/0004` in the event pass holds the CPU in the driver's transfer (C7/09E5, `--cputrace` of f205) until f245: no
FD/C2C1 ($0153 and both HDMA sets frozen: $7F:1508 = 70, $150C = 71) and no C0/A810 (the lead's integrate) for 42 frames.
On screen (`--hdma` of PEEK_SAVE states): BG1 HOFS 113 -- set B's word -- from f203 to f244, the lead at his words. The port's
WRAM was the cartridge's on every frame; its picture was not:

* the map drew at the live camera (114): field.c now draws it at the shown set's word -- `$7F:1508/150A` (set A) or
  `$150C/150E` (set B), the one FD/C2C1 built last (`$0153` bit 0), against `$1D87/$1D89` -- the camera less the difference;
* the lead drew at the host's (px, py), which had taken f203's step (314) that the VM commits only on the resume: on a
  parked frame (CtSceneMainLoopParked) the lead is drawn at his words.

tools/chest_box_close_cmp.py: 188 -> 230 of 320 frames identical (f203-245 exact); the rest are the chest box's typewriter
residuals pinned before.

## Source notes (moved out of the source, 2026-12-10)

* The endings' staff roll writes BG3 through WRAM, not through the map: ops 0x2A/0x2B have C0/274D zero $7E:C800
  (C0/75A0) and the NMI upload it over BG3's tilemap halves (C0/7F5D VRAM $7000, C0/7F58 $7400); op 0x32 has C0/278F
  write a line of the ASCII credits $FD:A000 into $7E:D800 and the NMI's C0/EC77 upload it at $0BE5 (move.c
  CtVmCaption274D / CtVmCaptionNmi); op 0x29 DMAs the caption font to the BG3 characters at $5000. From the first such
  upload into BG3's map the port's bake leaves BG3 out (CtFieldSceneSetVramLayers) and the compose draws it from the
  host's VRAM image (fieldBg3PlaneRow), until a build from the map replaces it (the entry fill C0/0AD8,
  fieldEntryTilemapFill; op 0xE5's style 4, the NMI's EB2F arm).

Detail that stood as comments in `src/core/room/move.c`, verbatim; the code keeps the ROM reference and points here.

* `src/core/room/move.c`, above `int CtVmCaptionNmi(uint8_t* r) {`:

  ```
  The field NMI's caption arms, C0/EAD1-EB77, after the four `CMP #01..#04` style arms (ct_vm.c):
    EB46 BIT #08 / BEQ / JSR C0/7F5D (VRAM $7000 <- $7E:C800, $0800 bytes: C0/7F62) / LDA #08 / TRB $46 / ... BRL EC15
    EB5A BIT #10 / BEQ / JSR C0/7F58 (VRAM $7400 <- the same)                       / LDA #10 / TRB $46 / ... BRL EC15
    EB6E BIT #20 / BEQ / JSR C0/EC77 (VRAM $0BE5 <- $7E:D800, $0BE7 bytes, VMAIN $80) / LDA #20 / TRB $46, into EB79
  One arm per NMI ($46 = 18 takes two NMIs). The 08/10 arms skip C0/EB79-EC13 (no CGRAM, OAM, text line or VRAM
  queue: ct_vm.c CtFieldNmiTilemapArm); 20 falls into it. Returns the arm (8, 0x10, 0x20) or 0.
  ```

* `src/core/room/move.c`, above `r[0x1D36] = (uint8_t)(r[0x1D36] | 0x04);         // 3E87 TSB -- test-and-set, not an assign`:

  ```
  C0/3E84: arm the BG3 caption/credits plane, then point $0BE1 at record N of the ASCII table at $FD:A000.
  Length 2, carry set, one exit. It calls C0/6E27 (decompress the caption font through JSL $C3:0002, i.e.
  ct_lz_decompress, then queue its DMA through C0/2DC8, which writes no WRAM) and C0/75A0 (zero the staging
  buffer). The $FD:A000 reads are LDA long,X, which does not wrap at the bank boundary, so no masking.
  DB is $00 throughout: $1D35/$1D36/$0BE1/$0BE9 are the bank-$00 mirror of $7E.
  ```
