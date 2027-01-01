# Chrono Trigger overworld (world map) format

Reverse-engineered from the ROM (workflow `overworld-re`, 3 finders + synthesize + verify, all
high-confidence; the 1000 AD decode was verified end-to-end). The overworld is a **separate engine
(bank C2)** from the field-scene engine (bank C0). Decoder: `assets/overworld.py`.

## Dispatch
`C0:0066` master location dispatcher: `LDX $0100 / CPX #$01F0 / BMI field / JML $C20000`. A location
index in WRAM `$0100 >= 0x1F0` enters the overworld; **world index = ($0100 & 0x1FF) - 0x1F0**, range
**0..7 (8 worlds)**. (assets/maps.py already flags field exit dests 0x1F0-0x1FF as kind `world`.)
World 0 = 1000 AD (reached from Crono's house ground floor's `world dest=0` exit).

## Data tables (all in bank C6, file 0x06xxxx; decode via `assets/lz.py` lz_decompress, the shared
## decompressor `$C30002` used by both field + overworld)
- `C6:FD00` (file 0x06FD00) = master descriptor ptr table: **8 u16 LOCAL offsets** into bank C6 ->
  the 8 per-world descriptors at `C6:FD10` + world*0x17 (23 bytes each; FD10,FD27,FD3E,FD55,FD6C,FD83,
  FD9A,FDB1). (Entries 8-15 are garbage = the first descriptor re-read; there are 8 worlds, not 16.)
- A **23-byte descriptor**; each byte indexes a bank-C6 3-byte-ptr subtable (0x80 high bit = none).
  Loader C2:2768-2A6D. Mapping (world 0 descriptor = `00 01 02 03 04 05 06 80 14 80 04 0B 04 05 06 07
  00 00 00 00 00 00 00`):
  - desc[0x00..0x06] -> `C6:FE20` -> tile gfx list (DMA'd to VRAM tile **512**), 4bpp, each LZ->4096B
  - desc[0x0C..0x0F] -> `C6:FDF0` -> tile gfx list (DMA'd to VRAM tile **0**), 4bpp, each LZ->4096B
  - desc[0x0A] -> `C6:FEA0` -> the land/structure **palette** block (512B; see Palette caveat)
  - desc[0x10] -> `C6:FF00` -> **L1** metatile/block defs (LZ->4096B = 512 blocks x 4 chips)
  - desc[0x11] -> `C6:FF20` -> **L2** world block-grid (LZ->12288B = 96 x 128 cells, 1 byte/cell)
  - desc[0x12/0x13] -> C6:FF80/FFA0 (aux, small); desc[0x15/0x16] -> C6:FFC0/FFE0 (exit/object data)

## Map format (uniform across all 8 worlds)
- **L2** = 96 (w) x 128 (h) grid, 1 byte per cell = an L1 block index. World = 96*16 x 128*16 = **1536
  x 2048 px**. (Width 96 confirmed by autocorrelation + a coherent render.)
- **L1** = 512 metatile blocks, 8 bytes each = 4 chips (TL,TR,BL,BR), each chip a little-endian u16:
  **tile = bits0-9, palette = bits10-12, priority = bit13, xflip = bit14, yflip = bit15** (the SAME
  SNES metatile encoding the field maps use).
- **gfx** = 4bpp 8x8 tiles. The two lists DMA to distinct VRAM tile bases (FDF0 -> tile 0, FE20 ->
  tile 512), so the 10-bit chip tile# indexes `[FDF0[0:512] | FE20[0:512]]`.
- Era -> world: W0=1000AD, W1=600AD, W2=2300AD, W3=65MBC, W4=12000BC, W5/W6=12000BC variants,
  W7=special (no field-scene exit; Epoch/script). W0 & W1 share L1 (the Guardia continent).

## GFX VRAM upload (C2:2CC1, disasm-confirmed) -- THE OVERWORLD HAS TWO BG LAYERS
The gfx-upload routine C2:2CC1 does FOUR WRAM($7F:9000)->VRAM DMAs (helper C2:2D70, X=src lo, Y=VMADDL,
A=len); VRAM tile# = VMADDL/16 (4bpp = 16 words/tile):
- JSR C2:2768 (FDF0, desc[0x0C..0x0F]) -> VMADDL $0000 = BG1 tiles 0-511   } the L1/L2 METATILE layer
- JSR C2:27DE (FE20, desc[0x00..0x06]) -> VMADDL $2000 = BG1 tiles 512-1023 } (what the L1 chips index)
- JSR C2:2826 (more gfx)               -> VMADDL $7000 = a SECOND layer (BG2/3 char base)
- JSR C2:2854 (more gfx)               -> VMADDL $7800 = the SECOND layer
=> CONFIRMED: BG1 gfx = FDF0 @ tile 0 + FE20 @ tile 512 (assets/overworld.py is correct here). The
"tiles look ~right but not 100%" is because the OVERWORLD COMPOSITES TWO BG LAYERS: BG1 = the L1/L2
metatiles (coastlines, structures, mostly transparent), drawn OVER a BG2/3 BASE layer that supplies the
ocean/grass texture (gfx at VRAM $7000/$7800). overworld.py renders only BG1 over a flat blue backdrop,
so transparent BG1 corners show flat blue instead of the base's ocean/grass -> the striped/incomplete
land. The base layer's own metatiles/tilemap are loaded by the master sequence C2:2C5C sub-loaders
(295E=L1, 298C=L2 are BG1; 29BA/29E8/2A44/2A16 load the rest incl the base layer) -- RE these to render
the full two-layer world. (CGRAM palette DMA confirmed: C2:2D4B, src $7F:8C00 len $200.)

## BASE LAYER RE'd (workflow overworld-baselayer-re): the overworld is 3 BGs (mode 1, $2105=$09)
- BG1 = land/structures (4bpp metatiles: L1 defs $7E3000, L2 grid $7E4000, tilemap VRAM $6000, char tiles
  0-511=FDF0 + 512+=FE20). LZ-loaded from ROM = what overworld.py renders.
- BG2 = a 2nd 4bpp metatile layer (defs $7E3800, grid $7E5800, tilemap $6800). NOT in ROM -- built at
  RUNTIME (MVN procedural fill C2:9AAD/9B0D + the overworld SCRIPT VM, desc[0x16]->C3:8B6C 5557B->$7F0400,
  whose tilemap-copy opcodes blit region data into the $7E grids).
- BG3 = 2bpp base ocean/grass texture (char VRAM $7000/$7800 from desc[0x08]->C6:FE20[0x14]->C4:F7AF 4096B
  + desc[0x14]->C6:FF40[0]->C6:C7F7 4096B; tilemap runtime-built). desc[0x12]/[0x13] (FF80/FFA0) = per-tile
  property/COLLISION maps (FFA0 = 64 rows x 48 bytes, 2 nibbles/byte; reader C2:6300 = row*0x30+col/2) -- useful
  for M3-C. Metatile expander = C2:09C5/0AAE (grid byte*8 + defs base -> 4 chips). Master seq builds BG1+BG2
  only (09C5 called $00=1,2; BG3 never expanded).
- FIXED in overworld.py: the block-def CHIP ORDER is +0=TL, +2=BL, +4=TR, +6=BR (engine C2:0AAE), i.e.
  [TL,BL,TR,BR] -- overworld.py had [TL,TR,BL,BR] (TR/BL swapped). Corrected -> terrain/structures now tile
  correctly. The remaining striped land = the missing BG2/BG3 base (runtime-built; full fix needs porting
  the C2 script VM + MVN builders -- large; or dump live VRAM $6000/$6800 via the oracle).

## EXACT RENDER -- SOLVED via a live engine snapshot (assets/overworld_live.py)
The displayed overworld is ASSEMBLED AT RUNTIME (BG1 = ROM L2 + script-VM region blits; BG2 base = MVN +
script VM), so the static ROM tables can't reproduce it -- but the live WRAM grids can. Captured a snes9x
save state standing on the 1000 AD overworld; the render now MATCHES the real world map (Guardia/Porre/
Medina/Choras/Sun Keep, blue ocean, correct tiles).
KEY CORRECTION: the displayed map is **96 x 64** (LANDSCAPE, 1536x1024), NOT 96x128. The live composited
grids are 6144B each: BG1 grid $7E:4000-57FF, BG2 grid $7E:5800-6FFF (block-defs BG1 $7E:3000, BG2 $7E:3800;
256 blocks x 8B). (The ROM L2 block is 12288B but only the top 96x64 is the live displayed map; reading
96x128 ran past the BG1 grid into the BG2 grid = the earlier "garbled bottom half".)
- Char: straight from VRAM (the save state's VRA block); chip tile# = VRAM tile (char_base 0). Palette:
  WRAM $7F:8C00 (256 BGR15; the CGRAM source). pal2 c4-11 = ocean blues, pal3 = grass greens.
- Composite (back->front): ocean-blue BACKDROP (the deep sea = fully-transparent metatiles over CGRAM 0,
  which the engine drives with a per-scanline HDMA blue gradient -- approximated as a vertical gradient) <
  BG2 (waves/grass, transparent) < BG1 (land/structures, transparent). Chip order [TL,BL,TR,BR] (C2:0AAE).
- Repro: `python assets/snes9x_extract.py <save.state>` (WRAM+VRAM -> build/) then `python assets/
  overworld_live.py`. Remaining nits: the HDMA ocean gradient is approximated; one small sprite/HUD box from
  the snapshot; wave-tile highlight is bright. assets/overworld.py (static ROM decode) stays as the
  structure reference but cannot match the runtime layout.

## LIVE EMULATOR BRIDGE (assets/bridge.py) + the exact-palette wall
There is a snes9x-rr Lua MCP bridge (file IPC: <proj>/tools/mcp/ipc/command.json + response.json). It
drives the LIVE emulator. WORKING ops: ping, read_memory (WRAM $7Exxxx/$7Fxxxx), write_memory, set_input,
capture_framebuffer (GD truecolor 256x224 -> decode: 11-byte hdr + w*h*4, bytes [a,R,G,B]). BROKEN in this
build: read_vram / read_cgram (the "readbyte_domain_arg" fallback ignores the domain -> returns garbage),
and PPU regs are open-bus. So the live CGRAM/VRAM are NOT cleanly readable; only WRAM + the rendered
framebuffer are. Verified live: $0100=0x1F0 (overworld w0); BG scroll shadow $7E0020/$7E0022 (wraps 0-511);
player/cam map vars near $7E0D84; phase-correlating two frames after set_input gives a clean scroll delta.
WALL on exact Python colors: deriving CGRAM from the rendered framebuffer needs the frame<->value-map
correspondence, which won't align (max ~11%): the ROM char vs live char + generic land edges + the ocean's
HDMA gradient + water-palette animation + sprites/HUD all confound it. So the pixel-exact OVERWORLD PALETTE
is not recoverable from this bridge build. The LAYOUT (grids) is correct; the C engine will render colors
natively (palette DMA + HDMA + anim). For a perfect IMAGE, capture/stitch live framebuffers (bridge.capture).

## OPEN (render polish, not the structure -- the L1/L2/gfx decode is verified correct)
- **Base layer / backdrop**: tile pixel 0 is transparent (SNES BG). The ocean is transparent metatiles
  over the backdrop; many LAND blocks also have transparent corners that in-game show a **base BG layer
  (BG2: ocean-blue at sea, grass-green on land)**, NOT a single backdrop colour. `overworld.py` currently
  fills transparency with a provisional blue (BACKDROP), which is right for the sea but leaves a striped
  look on land. The real base layer (a second metatile set, or a per-region backdrop) + the exact
  palette/backdrop are best captured from the engine's live CGRAM/VRAM via the oracle (drive to the
  overworld) -- TODO.
- desc[0x0A] -> C6:FEA0 (512B) is the land/structure palette (pal0-6 = browns/greens; pal7-15 mostly
  empty). It lacks an ocean-blue color 0, confirming the sea colour is the separate backdrop/BG2.
- The exit/object records (desc[0x15/0x16]) decompress cleanly but the per-record layout is unparsed
  (needed for M3-D location entry).

## The tilemap rebuild's direct-page words (C2/09C5)

The per-layer rebuild C2/09C5 (called with `$00` = 1, 2) leaves its working words in `$00-$1B` and the scroll
shadows when it returns. They are read later: C3/02DD (the seed, `ADC $0008`) folds `$0008` into `$0386` when the
world's window object calls it later in the same pass (the attract's 1F5 leg: the first seed call reads the last word
C2/0A55 stored). The port writes them in `owRebuildScratch` (src/core/world/world.c). All are 16-bit (09CC REP #20; the tables
are bank $C2 words), X = (layer - 1) * 2:

```
09DB-09E7  $20,X = $E3,X << 3 ; $26,X = $E7,X << 3
09E9-09F9  $14 / $16 / $10 = C2:0556 / C2:055C / C2:0562 [X]
09FB-0A06  $08 = $E3,X >> 1 when $E3,X is odd, else ($E3,X >> 1) - 1, and -1 -> $5F
0A08-0A13  $0A = the same from $E7,X, -1 -> $3F
0A15-0A29  $0C = ($20,X - (bit 3 ? 8 : 16)) & $1FF ; 0A2B-0A3F  $0E = ($26,X - (bit 3 ? 8 : 16)) & $FF
0A41       $02 = 18, then 18 rows of:
  0A6C  $00 = 16 ; $18 = $08 + $16 ; $1A = $0A << 6 ; $04 = $0A * 96 ; $06 = ($0E & $F0) >> 2 ; and 16 columns of
        0A90-0AA7  $04 += $60 (>= $1800 -> 0) ; $06 = ($06 + 4) & $3F ; DEC $00
  0ADC  $12 = ($0C >> 3, + $3E0 when >= $20) + $10   (then the row's two DMAs)
  0A4C  $08 += 1 (>= $60 -> 0) ; 0A57  $0C = ($0C + $10) & $1FF ; 0A62  DEC $02
```

## The fed tilemap against the whole world's cells (2026-12-25)

Asked of the port before the picture reads the world as one map: does the streamed tilemap ever show a cell the whole world's
block grid does not? A probe (branch claude/overworld-map-probe, 225657f0, not for merging) compares the BG1 and BG2 cells the
256x224 picture shows on every lit frame, mode 7 aside. The port played these route legs from their start states:

| leg | lit frames | worlds | frames that differ | the camera's largest step |
|---|---|---|---|---|
| 96 | 363 | 3 | 0 | 1 px |
| 97 | 1,276 | 3 | 0 | 2 |
| 98 | 819 | 3 | 0 | 2 |
| 102 | 625 | 3 | 0 | 2 |
| 104 | 6,345 | 3 | 0 | 8 |
| 105 | 5,693 | 2, 4, 5 | 0 | 2 |
| 107 | 1,311 | 2 | 0 | 1 |

16,432 frames, none apart. Leg 108 is NOT measured: it draws no overworld frame. The five checks on legs 104 and 107 were not
run with the probe; the same pad covers them. Build: sha256 d51861e5fa1a3127d5e9a014744c24425832250819b8d0f7ed237cf15530b43a.

## Who writes the cursors `$E3`-`$EA`, and who rebuilds the map (2026-12-26)

Asked before the port's comparison "a script moved the camera" (field_worldloop.c, `ow-script-cam`) went, later the same day: the
cursors were then kept twice, and a frame that found the two apart rebuilt the map. They are the WRAM's alone now, and the map is
rebuilt where the ROM does it, op 3E among them. Found by a search of
bank C2 for every store to those cells (the direct-page and absolute forms, read at their instruction boundaries) and by
tools/world_script_census.py's walk of the eight worlds' scripts. An indexed store with a far base would not show in that search.

| writer | how | the map after it |
|---|---|---|
| the world's load, C2/2720 (called at C2/23C0 alone) | the arrival cell - 10 / - 0E, both layers | the same load, C2/2C7D-2C88: C2/09C5 for each layer |
| the scroll, C2/0568 (05BA, 062F) and C2/066C (06BE, 0733) | one cell when a pixel step crosses it | the row or column that comes in, staged there and uploaded by the NMI. Callers: the lead (3702-371E), the vehicles (385B-3902, 468A-46A6, 4F93-4FAF), ops 32 and 51 (168A-16CE, 173C, 1751), class `$7849` (785B) |
| the block copies back into `$0000`-`$00EF`: 25DE (the world map's return) and 2E7E in C2/2E72 (the menu's return, 255D; the time gauge's, 2658) | the values they had | `JSR C2/2C93` (25F3, 2563, 266E), both layers again (2CB3-2CBE). After the gauge, 265E-266C skip it when `$7F01F4 & 0A` or `$7F01F5 & 02` and go back to the loop without state 1 (226A5 `JMP C2/23CF`): the Epoch's trip, `$027C` = 7 kept for its state 6. The port has the same branch (field_worldloop.c, `owGaugeTrip`). Compared frame by frame, 12000 B.C. to 2300 A.D.: 270 frames from `$027C` = 7, the scrolls, the cursors and the camera step the same (`ow_cells_cmp.py trip-2300`) |
| the scripts, ops 10 / 13 | 46 groups of eight stores, all eight cells | `3E 01` / `3E 02`, next in the same visit |

Between the eight stores and the two `3E` one group has another op: world 7's 0BDC, `10 48 1B` (`$1B48 = 0`). It cannot end
the visit: the loop C2/0F73-0F8C goes on while the handler returns other than 0, and C2/1285 ends in `LDA #0003 / RTS`.
C2/1947 (op 3E) returns 2, so neither does the first rebuild.

Measured on that group: the lost fight with Lavos (saves/lavos_re/l1df_lost, scene 1DF -> world 7 -> 1DC), the cartridge under
the rule against the port. From the group's frame (c2226 / p489) 912 frames of `$E3`-`$EA`, `$20`-`$23`, `$26`-`$29`, `$41`-`$48`
and `$1C` are the same, the second group (0C38, +590) among them. Pictures, -2..+48 and +586..+625: 91 frames, 0 pixels
different. The cells change with the screen off (`$1C` = 80, 3 and 2 frames). The port shows no frame of new cursors over the
old map.

One word differed there: `$24` / `$2A`. Op 32 moves BG3 with the pan (C2/16B4, 16F1); the port moved its camera struct and did not
store the WRAM word. It does since 2026-12-26: 897 frames the same (`ow_cells_cmp.py pan`). BG3 is off in that scene (`$41` = 13),
so nothing showed.

## The world's state that was kept twice (2026-12-26)

The WRAM is the true copy of the walk's state; the C copies beside it go one group at a time. The first group had no reader
of its own left:

| cells | the copy that went |
|---|---|
| `$1BF1` / `$1BF3`, the camera's step | five fields of `CtWorldCam`. The lead's visit stores the two words (C2/3725), a vehicle's too (`owStoreCamVel`), and the drift's visit reads and zeroes them (`owBg3Drift`) |
| `$1B32`, the entrance under the lead | `World.entryLatch`. A world with no scanner keeps the load's FFFF (C2/2C44) in the word itself |
| `$E3`-`$EA`, the cursors | the stores that repeated the steppers' own (C2/0568, C2/066C). The load's and the captured pan's stay: they are the first |
| the lead's +28, his facing | `World.pfac` |

`prevPhase`, `ppar` and `posShowX` / `posShowY` were written and never read. The world's validators (`--checkowcam` and the
rest) run on a WRAM of their own, so the port's stores never land on the cartridge's.

The second group is the camera: `$20`-`$2A` hold it alone, and `CtWorldCam` keeps only the BG3 objects' own state. The steppers
(C2/0568, C2/066C), op 32 (C2/164B), the drift (C2/75C3, 75FD, 7702) and the far call C6/E2B5 read and write the words. A
rebuild takes the camera from the cursors, `$E3,X` x8 into `$20,X` and `$E7,X` x8 into `$26,X` (C2/09D8-09E7), so
`CtWorldEnter` places cursors and words, and op 3E needs nothing else. The picture draws with `CtWorldShow`, what the NMI
latched of the words (C2/01DA-0211). Two starts put the words back after their rebuild, because the pan is between two cells
there: the new game's captured pan and a capture of a world.

The fourth group is the lead and the BG3 drift, each in its object's block. The lead (class $3404): +02 the phase, +14 / +18 the
place, +1A..+20 the velocity, +22..+25 the properties C2/39D5 read for the step, +2A / +2C the step's target. The init
C2/34F8 leaves +2A / +2C alone, so after a ride they still hold what the vehicle wrote. The drift (C2/7702, 77F2): +02 visited, +12..+18
the place with its fractions, +1A..+20 the velocity armed on the first visit; a spawned block's fractions start as its parent's
(C2/048A). The other two drifts (C2/75C3, 75FD) count in +22.

Still kept twice: the phase of the per-line wave (C2/7759, 7652). The staging ring `$7E:F000` and the tilemap (the picture reads only the C side) may follow one
day; no date.

## The party's place on a world with no lead (2026-12-26)

The world's load stores the place itself, C2/2703-271D: `$0283 = $0102 * 8`, `$0285 = $0103 * 8`, with no test for a lead.
After it only three things store the words: the lead's handler (class $3404), a vehicle's module and an event. On a world
whose script has spawned no lead -- a cutscene's -- they keep the load's values.

The port ran its own mover there as well, and stored that mover's place on the first frame. It is normally the same place. After
a vehicle, the mover restarted from the `$0283` / `$0285` of the world before: ch24, loc 1DD back to 1F6 at the cell
(145,53) -- the cartridge has `$0285` = 01A8 from its f494, the port 0198, with `$0103` turned from 35 into 33, on all 999
frames of the visit after its load. The place shows nowhere on such a world: 122 pictures of the three visits (119 with something on them) were
the cartridge's before the fix and after it. The port now stores the two words in the load (`CtWorldEnter`) and has no mover
without a lead. Check: `ow-party-place-on-a-world-with-no-lead-vs-cartridge`.

## Host drawing notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/app/host_world.c`; the code keeps the ROM reference and points here.

* **Widescreen gulls (a mod), `owGhosts`.** A world object that checks its own visibility (C2/78A1: the view plus 16 px)
  is killed by its script as it leaves the 256 columns, so the new-game pan's gulls vanish at the extra strip. The
  widescreen draws such an object on, in the picture only: a copy of its block takes the same op 0x31 steps
  (`CtWorldGhostStep`: its 16.16 velocity and its anim sub-VM) until it leaves the wide picture. Only an object standing
  on op 0x31 is drawn on, and nothing but the copy is run or written. A lost object flies on in its own list
  (`g_owGhostFly`), because the ROM gives its block to the next gull it spawns.
* **The world map's screen and the time gauge under the mods, `owOwnPic`.** Both are one picture of mode 7 shown in place
  of the walkable world, which the frame goes on composing under them. The widescreen's sides and the frames between are
  made from that world's parts, so neither is drawn there: the sides are black, as the extra lines are
  (`fieldTallWorldOn`), and the frame is shown still. The frames without an NMI around them (`owOff`) are the same.
  The world's mosaic, as the map opens and closes: `owRasterNative` has none, so such a frame is moved as it was drawn.
  `tools/ow_own_picture_cmp.py` (issue #473).
* **The entry song (`worldEnterSong`, `worldIntroLoaderSong`).** A location >= $1F0 goes straight to the world engine
  (C0/0066 `CPX #01F0 / BMI / JML C2:0000`). C2/2C50 seeds $02AE from the field's $29AE; C2/2F0F, unless $7F01ED != 0,
  zones it: the arrival cell's region (C2/62ED) indexes $1B9B, and cmd $10 (PLAY) is posted with `JSL C7/0004`. The
  tables live in the world image, the mailbox $1E00 in the host's. C2/2F0F is one arm of the loader script's dispatch at
  $7F:040C (`34 0F 2F` at $7F:0445): $0104 & $80 picks the cutscene loader at $7F:046D instead, whose first op `3D 11`
  plays song $11 (the new-game 1000 A.D. entry). $0104 is committed by C0/0CBE from $0116, whose bit 7 the op 0xE0
  handler sets (C0/3ADF TSB $16). The port overlays a captured seed (CT_ASSET_WORLDINTROSEED) taken past the loader's
  first ops, so the host walks the dispatch over the seed's script bytes and plays the chosen loader's `3D` op through
  `CtWorldScriptPlaySong`. The balloon SFX (`3B 45 80` at $7F:0789) is voiced by the loaded song's samples; a wrong song
  changes its instrument.
* **The objects' bootstrap (`owBootstrapObjects`).** objSnap, a captured object array in the world blob, is a harness
  fixture, used only by `--loadwram` (the seed is a captured WRAM) and the CT_OWBOAT_SHOT canary. CT_OWSNAP=1 forces the
  snapshot path. Known gap: in worlds 1 and 4 a few objects take other slots than the cartridge's, because C2/048A's
  first-fit follows when spawns and deaths happen, and the port's deaths are not on the cartridge's frames.
* **The Black Omen's art, C2/2D91 (`owBlackOmenArt`).** From the loader's OBJ half (C2/2D6A, the entry's and the
  rebuild's): from story D4 ($7F:0000 >= D4) the Black Omen's picture on four worlds ($0100 = 1F0 / 1F1 / 1F2 / 1F6,
  M 8-bit, X 16-bit):
  - 2DB1 (1F0) / 2DCD (1F1) / 2DF3 (1F2) / 2E0F (1F6) JSR C2/7B5A: C6:FDF0's entry 3 (C5:C6ED) through C3/0002 into
    $7F:9000; `REP #20 / LDX #9000 / LDY #0C00 (1F6: #0000) / LDA #0800 / JSR C2/2D70`: $800 bytes of it to VRAM word
    $0C00.
  - 1F0 / 1F2: `LDA #00 / LDX #0A40 / JSR C2/7B7F`; 1F1: X = 0A80, or 0A60 with `$1BA8` bit 7 (2DDE-2DE8): C6:FEA0's
    entry 3 (C3:CFF5) into $00:X -- the CGRAM shadow's OBJ palette 1 (or 3 / 2), which the first NMI uploads (C2/01A6,
    $4C bit 1).
  - JMP C2/7B9F: C6:FEA0's entry 18 (C3:DF3E) into $7E:C600.
  - `$1BA8` is this entry's: C2/23BA `JSR C2/26D6` (`$7F:01F0` -> `$1BA7`, 16 bytes; `$7F:0000` -> `$1BA6`) comes before
    C2/23C3 `JSR C2/2C1D`, the loader. MEASURED on playthrough leg 137j (1F1 entered twice, Robo left at work between
    them): `$1BA8` = 80 at f4279 (C2:26E5), the shadow's row B = the world packet's at f4305 and never written again; the
    port copied the block after its loader and put the palette on row B from the first visit's 00 (280 px, fixed
    2026-12-17; check playthrough-branch-fiona-robo-stays-*).

  All of it runs in the load's NMI-off stretch (leg 133: C2/2D6A f40 line 214 -> C2/2D6D f41 line 185, 317,562 master
  cycles), so its cycles are the load's: returned when `cyc` is given (the price, nothing written), else performed.
* **The loader's BG char packets, C2/2CDF.** C2/2CDF JSR C2/27DE: SEVEN packets ($C6:FE20 table, ids [$ED+0..6]; a set
  bit 7 keeps what is there) into $7F:9000 + k x $1000 (-> VRAM $2000); C2/2CEE JSR C2/2826: id [$ED+8] ($C6:FE20) into
  $7F:9000 (-> VRAM $7000); C2/2CFF JSR C2/2854: id [$ED+$14] ($C6:FF40) into $7F:9000 (-> VRAM $7800). The port's world
  BG reaches its VRAM another way; what `worldLoadObjFromRom` makes is the WRAM the ROM leaves in $7F:9000-FFFF after
  the load, which a later field sprite may read past its own sheet. MEASURED on the rule's cartridge, playthrough leg
  150 (loc 1F6 at f972: `$7F:B440` 4A4DC001 from f987-991): loc 135's objects 13/14 (class 02, frame FF's record
  E3:BE28, tile indices up to CE past their 0x80-tile sheet) blit `$7F:B440-B5FF`; the port carried C2/2768's image
  there (tiles 062-077, f24084-24087).
* **C2/012F, the direct-page init.** `MVN` zero-fills $0000-$00EE, then `LDA #80 / STA $1C / LDA #09 / STA $1E /
  LDA #01 / STA $2D / STA $33 / INC $3B / INC $3D / LDA #17 / STA $41 / LDA #13 / STA $42`. $41/$42 are the TM/TS
  shadows the NMI copies to $212C/$212D (C2/027D-0284); the composer gates its layers on $41, so they are set before any
  object script can change them. The zero-fill also resets the BG3 (cloud) scroll $24/$2A for a world that does not
  drift it.
* **The scroll cells `$E3,X` / `$E7,X` at entry.** They stand before the rebuild reads them (C2/09DB `LDA $E3,X / ASL x3
  / STA $20,X`, C2/09E2 `LDA $E7,X / ASL x3 / STA $26,X`): the camera's, as the entry placed it. They were written a
  frame later in the port, after C2/0132's clear, so the rebuild left `$20..$2B` at 0000. `$0027` -- BG1's vertical
  scroll, high byte -- is the fight loop's iteration counter afterwards (C1/8121 `INC $0027`: its handlers run on odd
  counts, C1/82A2), so a fight after a world map began a pass off. MEASURED on the rule's cartridge, playthrough leg 150
  (1F6 entered on f972): `$26` 0198 from f1008 (C2/09E9), 01 still in `$0027` when the fight of f3600 begins (its first
  handler pass on the count 3, f3754); the port's `$26` stayed 0000 and its first pass ran on the count 1, two frames
  early -- a party member's turn came ready inside those frames and the practice fight took another road.
* **The fade mutex `$1BEC` / `$1BF6`.** C2/23B4 `STZ $1BEC` / C2/23B7 `STZ $1BF6`, after C2/0471 and before C2/26D6.
  The fade-in (C2/2105) tests `LDA $1BF6 / BNE ->218D` at C2/2116 and, on a set byte, ends without lighting the world.
  MEASURED, playthrough leg 96 (the hut's exit onto 1F3, 65,000,000 B.C.): the seed carries $1BF6 = 01 (the field
  menu's code at 7E:70BB wrote it in leg 95); the cartridge clears it at f130 (C2:23BA) and fades the world in from
  f165, the port kept it and showed black for the whole visit.
* **C2/26D6, the flag block.** `REP #20 / LDX #01F0 / LDY #1BA7 / LDA #000F / MVN $00,$7F` -- 16 bytes $7F:01F0 ->
  $7E:1BA7; `SEP #20 / LDA $7F0000 / STA $1BA6`. The object bootstrap tests these flags (`26 A9 1B 01 5D` and others) to
  pick the attract's cutscene set over the interactive one (sequence_table.md sec. 9.12). $1BA6 is set after
  worldInit's 16-byte copy to $1B9B, so it replaces the blob's byte there.
* **C2/0471 clears the class words only.** The other 62 bytes of a block keep what the field's object page held there
  until an allocation writes them, and the field finds them again when it comes back. MEASURED, the rule's cartridge,
  playthrough leg 84: `$1608` / `$160A` (the facing of two objects of loc 028 that no script turns) read 01 from the
  leg's start through the 1F0 visit of f1209-f2699 and after it; the port zeroed the whole area at the world's entry and
  the two stood facing up for the rest of the leg (281 px on its end picture).
* **The gulls' frame (`worldDrawAmbientSprites`).** The tile the anim sub-VM's current op-4 descriptor names, mapped to
  its atlas slot by ow_gullmap.h (derived by pixel identity). The ROM's cadence, 1CA(4) -> 1CC(6) -> 1CA(4) -> 1CE(6)
  with a 30-tick glide hold every third mid (C3:E6A2), comes from the sub-VM's dwell. The velocity test lets every
  moving $0F63 object in, but the ROM decodes each object's own descriptor (C2/0D08). Only a one-piece frame whose tile
  is in the gull map is drawn, so world 2's walkers are not drawn as gulls. An object on the draw list is parked on an
  op-4 frame, so the descriptor exists. A sprite just off the left/top edge draws at negative x/y instead of wrapping
  to the far edge, so it does not flicker at the boundary (the boat loop does the same).
* **The OBJ layer (`worldObjLine`).** The compose is PPU-style: the camera view from the streamed tilemaps (BG2 under
  BG1), the player marker and a banner strip when standing on a location entry. The sprites are what C2/0CEA put in the
  OAM shadow (world.c `CtWorldOamBuild`) one frame earlier, drawn from the VRAM the loader filled
  (`worldLoadObjFromRom`) with OBSEL $60 (C2/0048: 16x16 / 32x32, name tables at VRAM words $0000 and $1000). The PPU's
  evaluation, transliterated: sprites in OAM order until 32 are in range, then walked backwards fetching at most 34
  tile slivers, so the lowest index ends up in front; one pixel and one priority per column. Row phase: an OAM y of N
  first shows on fb row N (the BG's extra line is OW_BG_VLINE's). The era placard in the widescreen: the placard is an
  object at (8,192) in screen space, the view's bottom-left corner, so in a wider picture its figure
  (`owPlacardFig`: the script object whose frame is one of the poses $75-$7B) is drawn `placardDx` further left. Nothing
  else moves.
* **The figures (`CtFrameWorldFigs`, frame.h).** What those sprites are: one figure a node of the draw list, in the list's
  order. A node holds the object's place, its descriptor (bank and address), its attributes and its tile base; the port
  also notes, as C2/0B53 fills it, the object's block, its class word and, for the classes that carry one, its place in the
  party (+24). The class says what a figure is and nothing else does: the scripts' objects are all class $0F63 and stay
  "a script's object, frame so-and-so", also where they show the party's own frames (2300 A.D. in the demo). The pose
  (the $C3:E000 id whose script opens with the frame) is worked out where it is asked for; many frames belong to several
  poses or only to the middle of one. The list holds 64 nodes (C2/0BF6 writes 64 links, C2/0C4D copies them back each
  frame, $7E:B000-$B3FF) and the ROM does not check for its end; the most seen is 23. `CT_OWFIGCMP` makes the OAM again
  from the figures and says if one was left out.
  A block given to another object does not mislead the frames between, which match figures by block from one frame to the
  next (measured 2026-12-25, ~1,970 reuses over the map's checks, the demo and the flights): on lit frames the new figure
  came three frames after the old one at the soonest; the ones on the very next frame were all on black, the same
  descriptor put back in its place.
* **Window 1's table (`owWin1Line`).** HDMA channel 2 (DMAP $40 = indirect, one byte a line, B-bus $2127 = WH1, window
  1's right edge; enabled through the HDMAEN shadow $004A bit 2) walks the table at $7E:8A42: `F0 <p1> F0 <p2> 00` --
  112 lines from p1, 112 from p2 (bank $7E), then the register holds. p1/p2 are the entries the NMI's C2/02C2 copied
  from $8A25/$8A27. Window 1's left edge is WH0 = the shadow $003B (C2/025F `LDA $3B / STA $2126`).
* **The main screen inside window 1 (`owWindow1Pass`).** `sub` = the picture before the clouds pass, i.e. the sub
  screen: BG1 + BG2 + OBJ, TS = $13, unmasked, TSW = $44 = 0. The pass evaluates the 1F5 leg's set (enables 1F, TMW =
  13: BG1, BG2 and OBJ masked, BG3 not): inside the window the main screen is BG3 where it is opaque, mathed with the
  sub screen as CGADSUB says, else the backdrop (CGRAM 0, no math). Another set of enables is reported once and drawn
  the same way. The widescreen (`g_owWide`): a window that only hides the view's left edge (the columns the streaming
  rewrites, under 8 px from column 0, as the flyover's `0..0`) is not drawn; a window that reaches the view's edge as a
  wipe does carries on into that side.
* **Indirect HDMA tables (`owHdmaWordAt`).** The Black Omen's wave on BG2, C2/7C56 / 7C97: `n ptr` records, n = 1..80
  lines with one transfer (80 = 128), 81..FF = n - 80 lines with one unit a line (two bytes for DMAP mode 2, the
  write-twice scroll registers), 0 = the end, after which the register holds. Screen row y is table line y +
  OW_HDMA_LINE = y, as for window 1 (`owWin1Line`); tools/ow_wave_cmp.py (world 1F5) and tools/epoch_board_cmp.py --omen
  check it. Both waves move a line a frame, so a one-line index error looks like a one-frame picture lag. (Mode 7's
  matrix has its own, OW_M7_LINE.)
* **`OW_M7_HDMA_LINE` = 0.** A matrix TABLE's entry for screen row y is y, as every other HDMA table's: the oracle's PPU
  (snes/snes.c) inits HDMA at line 0 with no transfer (`dma_initHdma`), and the transfer a line makes at H 1104 is what
  the next line renders with (`ppu_runLine` at H 512 of lines 1..224) -- so line s, screen row s - 1, shows table unit
  s - 1. MEASURED on the rule's cartridge, playthrough leg 109 (the time gauge, f8584-f8640): with entry y + 1 the swirl
  stood a line -- a pass, since it moves a line a frame -- ahead of the palette the same NMI uploads, and every twelfth
  picture (a palette cycle's step) was the cartridge's geometry under the other palette (33000 px); with entry y every
  picture is the cartridge's.
* **`worldComposeAt`'s maps.** The view is drawn from the streamed tilemaps the ROM keeps (`CtFrameWorldMap`); a wide or a
  tall pass from the whole world (`CtFrameWorldLand`: 192 x 128 cells straight from the block grids, and the camera on
  them), since the streamed ring holds the far side of the world past a few columns. A register's scroll on a line counts
  the ring's 512 x 256 pixels, so on the whole world it is taken at the place nearest the camera. A wide pass
  changes no state (the lead's one-frame pose pipeline is the view's). While `g_mot` is set every pixel's owner is
  recorded (motion.h): the BG layers at their scroll, the clouds at theirs, each OAM entry by its index.
* **The mosaic.** $2106, the shadow `$1F` the NMI pushes: the size - 1 in the high nybble, BG1-BG4 in bits 0-3. ppu.c's:
  a layer it covers takes, for the pixel at screen column x, the one at x - x % size, and for scanline L the one at L -
  (L - start) % size -- start is 1 when the register was written in the vblank (`ppu_handleFrameStart`), so a screen row
  y takes y - y % size. The widescreen's columns count from the SNES screen's left edge (X0). Like every register the
  NMI pushes, the picture takes it from the shadows the last pass left (C2/01D5 `LDA $1F / STA $2106` runs before
  C2/051D's pass): `g_owZpShow`, the direct page as it stood before this frame's pass (latched with the camera).
* **The time gauge's picture (`worldComposeGauge`, C2/6A34: BGMODE 7, ppu.c's mode 7).** BG1 is the mode-7 plane: its
  map in VRAM's low bytes (128 x 128), its 8-bit chars in the high bytes, the field repeating (M7SEL 0); the matrix
  A..D a line at a time from HDMA (the swirl, C2/6F85: channels to $211B-$211E), else the shadows $2C-$33; the scroll
  $20 / $26 (13 bits, FF80 / FF90) and the centre $34 / $36. The era markers are OBJ (OBSEL 03). The needle is window 1
  (C2/6CC1's edges, channel 1 to WH0 / WH1): CGWSEL 10 keeps colour math inside it, CGADSUB 17 adds the fixed colour
  ($47-$49 = 0F) to BG1 and OBJ palettes 4-7 there. Layer order in mode 7: OBJ3 > OBJ2 > OBJ1 > BG1 > OBJ0; the
  backdrop CGRAM 0.
* **`owNmiOffFrames`.** Bank C2's NMI on after an NMI-off stretch (`LDA #81 / STA $4200`, then C2/046E's wait for
  `$4B`: the time gauge's C2/6A91 and C2/2683, the world map's C2/63B5 and C2/260C). Its C cycles cross floor(C / F)
  vblanks (the rule's phase-0 start; F = a frame less its refresh, 262 lines of 1324), and the NMI comes at the next
  vblank -- unless the stretch ends inside the vblank it last crossed (lines 225-261): RDNMI's flag is still up there,
  so enabling the NMI raises it at once (snes.c `$4200`), a frame earlier. C2/0454 does not count that NMI (C2/0346
  waits for the next change of `$4B`), so N counted NMIs take N + 1 passes (`*early`).
* **The colour math's registers (`worldComposeAt`).** The CGADSUB shadow $0046, pushed to $2131 every frame (C2/0296
  `LDA $46 / STA $2131`) and set by each world's load script (op 0x13 at $7F:0405): world 0 (1000 A.D.) 0x44 = BG3,
  half; world 1 (600 A.D.) 0x04 = BG3, full add; worlds 2/7 0x3F. It travels with the world snapshot (blob fmt 5).
  Every register comes from the shadows as the NMI pushed them, before this frame's pass (C2/0240-02AD, then C2/0333
  JSR C2/051D): a world script's op 0x13 that writes them in pass N shows on picture N + 1. MEASURED, the attract's
  1999 A.D. flash (loc 1F7): C2:12C8 sets `$46` = 3F / `$47-$49` = 1F in the pass of cartridge f2920 and the picture
  turns white on f2921-f2924; read live, the port was white a frame early (f2920) and dark a frame early.
* **The colour math's operand.** The same NMI block writes CGWSEL from $45 and the fixed colour from $47/$49/$48
  (C2/029B `LDA $47 / ORA #80 / STA $2132` = blue, `$49 | 40` = green, `$48 | 20` = red). CGWSEL bit 1 set = the sub
  screen (world 0's `$45 = 02`), clear = the fixed colour (1999 A.D.: `$45 = 00`, `$46 = 8F` subtracts `$47-$49 = 10
  10 10` from BG1-BG4; the OBJ fires take no math). That arm is snes/ppu.c `ppu_handlePixel`'s, applied after the
  painters from the layer each pixel ended on.
* **Window 2 masks the layer on the main screen.** W12SEL $38 (bit 3 / 7: window 2 on BG1 / BG2, bit 2 / 6 inverts it)
  and TMW $43 (bit 0 / 1). Window 1's sets are `owWindow1Pass`'s (after the composite); a layer with window 2 alone
  loses its pixel in the painter, so BG3, the backdrop or a sprite shows through. Window 2's edges: channel 2's WH2 /
  WH3 (C2/7957's DMAP 41 over $2128) on line y, else the pushed $3D / $3E. MEASURED on the rule's cartridge,
  playthrough leg 104 (65,000,000 B.C., the impact): from f91654 `$38` = 88, `$43` = 13, the disc C2/7981 draws is
  CGRAM 0's white with the fires over it; the port kept the map there (18000-31745 px, f91660-f91708).
* **The lead's pose.** The pose is the lead block's own descriptor. C2/3404 installs the stand / walk / fidget scripts
  on the lead block through C2/1CDA and ticks them with C2/0E1D (world.c `CtWorldLeadAnimFrame`); the op-4 record names
  one 16x16 OBJ piece (tile $100..$10E/$160 in the high name table, attr +0F = $A8: palette 4, priority 2) at (posX -
  HOFS + dX, posY - VOFS + dY), C2/0D08's decoder. One frame of pipeline: C2/0CEA's shadow from NMI N is DMA'd at NMI
  N+1 (C2/0184 runs before the object pass C2/051D), so the raster shows the previous compose's pose. The atlas (ct.exe
  --owsprite) is keyed by tile name (fac = $FE, par/mov = the 9-bit name); the H/V flips are the descriptor's bits
  14/15.
* **The sub-screen operand (CGWSEL bit 1 set).** On the layers the painters left unmathed -- BG1, BG2, OBJ palettes 4-7
  and the backdrop (BG3's pixels took theirs in the painter; OBJ palettes 0-3 never math): the main pixel plus or minus
  the sub screen's, halved when bit 6 is set; where the sub screen is its backdrop, the fixed colour and no half. The
  prevent modes test the colour window as the fixed arm's do. MEASURED: 1F7's record (TS 04, CGWSEL 02, CGADSUB 03:
  BG3's green grid added to BG1 / BG2, playthrough leg 44 f2400) and the Blackbird's flight (TS 01, CGADSUB 12, leg 115
  f10200).
* **The fixed-colour operand (CGWSEL bit 1 clear), `ppu_handlePixel`'s arm.** The main-screen pixel, on a layer CGADSUB
  enables (0-5; OBJ palettes 0-3 are layer 6 and never math), plus or minus the fixed colour, halved when bit 6 is set
  (with the fixed colour as operand the half always applies), clamped to 0..31 per channel. CGWSEL's clip (bits 6-7)
  and prevent (bits 4-5) modes 1 and 2 test the colour window (`owColorWin`): window 1 and / or 2 as WOBJSEL $3A
  enables them (bits 5 / 7, inverted by 4 / 6), joined by WOBJLOG $40 bits 2-3 (OR, AND, XOR, XNOR), from the shadows
  the NMI pushes (C2/025A-027A). World 1F5 after the Ocean Palace uses prevent 1 (math only inside) with an empty
  window 1, so no math applies anywhere and its clouds stay grey.
* **The frame between two overworld frames (a mod).** At `t` (/256), k x k output pixels a picture pixel, drawn from
  what the frame is made of (`OwNat`): BG1 / BG2 from their tilemaps at the camera's scroll at t (and BG2's own on top),
  BG3 at its own (the drift's continuous offset, `CtMotFit`; the per-line wave as the frame had it), the OBJ layer's
  pixels at their object's place at t, in `worldComposeAt`'s own order -- the priorities, the clouds' math, the fixed
  colour; the screen-fixed pixels (the window, the placard's move, what the assembly changed) from the frame. 0 = cannot
  (the caller reprojects).
* **The exit's two posts (`OW_EXIT_POST_AT`, `OW_EXIT_POST_GAP`).** The world's main loop, state 2 (C2/24D5: every exit,
  into a location or another world): its two posts before the JML. Under the rule they start after the NMI's pad latch
  (C2/84F9 `BIT $4212 / BNE` exits 20 cycles past the pad wait); the main loop runs free to C2/246D's `STA $4200` = 00,
  and from there the NMI is off and the cycles are real: C2/2470 -> C2/24F0's JSL is 2,178 master, and the $83's JSL at
  C2/2501 enters C7:0004 156 past the $82's RTL (measured on route leg 15, the world -> 078).
* **C2/3567's arms.** On the input frame (the mover's phase 1) of free roam the lead reads the held remapped word $00F8
  -- A (0x0080, unless `$1B32` is negative: C2/35E5) and X (0x0040, C2/35F3: the main loop's menu poll) first, then Y
  (0x0001) with the storyline >= 0x49 -> `$027C = 9` (C2/3605-3614, the exchange), then Select (0x0004) -> `$027C = 6`
  (C2/35FC, the world map), then the d-pad. Both stores branch to the idle path C2/35B3, so the lead takes no step that
  frame.
* **The entrance on a held A, C2/35EA-35F1 `LDA #03 / STA $027C`.** The entrance is taken on the lead's input frame,
  with A HELD in $00F8 (the level, not a fresh press). MEASURED, the rule's cartridge, playthrough leg 105 (Zeal, world
  1F5): A held from f8783 while the lead walks up onto the skyway's cell (C2:3742, arrives f8785); the input frame
  after the step takes it (state 3's eighteen NMIs, `$0100` = 185 at f8804, C2:24AF). The port entered on A's first
  frame only, which fell inside the step, and walked on: the third skyway was taken 800 frames later.
* **...and the store is the handler's own.** `$027C` reads 3 from the lead's slot on, so the blocks after it in this
  pass -- the followers, C2/3B1B `$027C` not 0 / 1 -> the stand and the tick -- take no step, and the lead idles (35F1
  BRA ->35B3). MEASURED on the rule's cartridge, playthrough leg 76 (world 1F3, A on an entrance on f593): `$027C` 01 ->
  03 on f593, the followers' Y `$0D88` / `$0DC8` 02B6 / 02A6 from f592 on and their +28 01 with the stand's script
  (`$0D7B` = C3:E14C) on f593. The port stored the 3 after the pass: a pixel more and the walk's pose on that frame.

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/app/field.c`; the code keeps the ROM reference and points here.

* **The host's `$0104` and `$027C` on the overworld** (`src/app/field.c`, above `if (!menuPhase && !owBootstrapObjects()) wr[0x027C] = (uint8_t)(g_owNoMarker ? 0`).
  ...but not $0104. Walking writes no $0104 on the cartridge: its thirteen C2 writers are all transitions (the
  exits' `AND #FC / ORA $0028,X`, 44B4 4596 464F 4EAB 4F13 480C; the special arrivals' `LDA #01`, 34F0 478F 47B9;
  the scripts', 1141 24B6). It is the arrival byte C2/3533 reads into +28 at the lead's init, so a save on the
  map keeps the arrival byte, as the ROM does.
  $027C is the overworld module state, and the menu's entry gate reads it (C2/356A CMP #01). Under the bootstrap
  (the cartridge's model) the world load zeroes it (C2/2C1D's `STZ $027C / $027D / $47 / $48 / $49 /
  $0280..$0282`) and the world's own script raises it with op $13 (`13 7C 02 01`; world 0's at $7F:0468, the
  store at C2/12C8): cutscene is the default and interactivity is opted into, so the attract's flyover never
  runs that op. A replayed snapshot (no bootstrap) would never raise it, so this writes the settled value:
  1 = free roam, 0 = cutscene (what g_owNoMarker tracks). Not written while the menu owns the module (C2/35F3
  set it to 5). Both values are inside the music object's {0,1,7} gate (C2/2FDA).
* **The entrance latch is `$1B32` (the scanner, class $3264)** (`src/app/field.c`, above `if (!(wd.wram && CtWorldHasObjClass(wd.wram, OWOBJ_CLASS_ENTRYSCAN))) wd.entryLa`).
  $1B32 has one per-frame writer, the entrance scanner (class $3264, C2/3264: the cell of $0283/$0285 through
  C2/32CD, forced to $FFFF while $0282 bit 1 is clear), and the bootstrap spawns it on the interactive branch
  only. With no scanner the latch keeps the world load's value (C2/2C44 `LDX #FFFF / STX $1B32`), and so does
  $1B58, the name the banner object shows (C2/2C32 `STZ $1B58`; C2/3349 -> C2/6263 is its only writer).
  With one, C2/35E5 reads what it wrote: the latch is `$1B32`. (A stand-in here re-scanned the mover's cell on every
  boundary frame from its top pair's bit 2; the scanner only looks when `$0282` bit 0 says the lead arrived -- C2/3550's
  lead init or C2/375F's step, CtWorldLeadArrive -- so a lead set down on an entrance another way, the Epoch's party off
  at Death Peak (props 8 / 0 above it, `$0282` = 02, `$1B32` = 007E), kept the cartridge's latch and lost the port's.)
