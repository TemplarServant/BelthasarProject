# Where the map's art comes from, and what names it

2026-12-23. The survey before DECOUPLING_PLAN's P6 step 8 (tiles in art packs): for each cell of BG1, BG2 and BG3, which
resource of the ROM its picture is, what picks its colours, and what changes either while the game runs. Then the choice of
the unit an id names. The counts are `tools/tile_census.py`'s, from the ROM; `--list` prints the resources of each location.

## 1. The resources a location names

The location record is `$F6:0000 + loc * 14` (C0/0960 `LDA $F60001,X`). Every pointer below is three bytes long.

| what | named by | table | goes to |
|---|---|---|---|
| BG1 / BG2 characters, 4bpp, up to six packets | record +1, the tileset: `$F6:1C00 + ts * 8`, entries 0-5 | `$F6:2220 + packet * 3` | VRAM `$2000 + slot * $800`, `$1000` bytes; slot 5 `$0F80` (C0/09CE-09D3; C0/6D2F) |
| the animated tiles' characters | entries 6 and 7 of the same list | the same | `$7F:6000`, `$7F:7000`, whole, no DMA (C0/6D65, C0/6D97) |
| BG1 / BG2 metatiles, 512 x 4 words | record +1 | `$F6:2100 + ts * 3` | `$7E:B000` (C0/09DD) |
| BG3 characters, 2bpp | record +2 | `$F6:2220 + packet * 3`, the BG1 / BG2 table | `$7F:5080`, then VRAM `$5000`, `$1000` bytes (C0/6DCF) |
| BG3 metatiles, 256 x 4 words | record +2 | `$F6:21C0 + b * 3` | `$7E:C000` (C0/0A14) |
| the colours | record +3 | `$F6:24C0 + pal * $D2`: rows 1-7, colours 1-15 | `$7E:2022..`, then CGRAM (C0/7084, C0/712E) |
| the map | record +4 / +5 | `$F6:1E00 + map * 3` | `$7E:3000 / 3040 / 3080`, the ninth bit in `$30C0` bits 0 / 1 (C0/A33B) |

`$FF` in the record or in the list loads nothing: VRAM, and the metatiles, stay as the location before left them. 17 locations
have no BG1 / BG2 tileset. No tileset uses entry 7. 53 tilesets are in use.

A metatile's word is `character | row << 10 | priority << 13 | flip x << 14 | flip y << 15`, corners TL TR BL BR.

- **BG1 / BG2.** Character n >= 256 is slot `(n - 256) >> 7`, place `(n - 256) & 127`. Characters 0-255 are VRAM `$1000-$1FFF`, the
  sprites' second name table: no packet of the map. The maps of one tileset (04) ask for four of them (80 cells).
- **BG3.** Character n is the packet's n-th; 0 is no drawing.
- A character no packet loads shows what VRAM held: 11 cells of BG3, and 1152 cells of one location, 1DF (the Lavos Core), whose
  tileset has no slot 0. Those are blank fill, not missing data: metatile 0 is `$0100` four times, the whole of BG2 and part
  of BG1. The way there is 1DB's script (`DF`), whose tileset 2E has a slot 0 that begins with a clear character. MEASURED on
  the cartridge (saves/lavos_re/l1df_lost.state): VRAM `$2000-$200F` is zero under a tilemap of `$0100`. The port draws
  nothing there either.

**The colours.** The palette is the location's (record +3), one for the three layers; the row is the metatile's word's. BG1 / BG2
take row * 16 + colour, BG3 row * 4 + colour. So a character has no colours of its own: of 19,313, 2,174 are shown in more than
one row, and each may stand in locations of several palettes (13 pairs of palette and row for one).

## 2. What changes in play

| what | writes | the cell's art afterwards |
|---|---|---|
| animated tiles, FD/E022 (field_bg_anim.md 2) | four characters of VRAM `$2000-$4FFF` a step, from `$7F:6000 + s * 32` | the same cell, another character: entry 6's packet, place s. The DMA's source says which. 328 characters of 53 tilesets are shown so |
| tile copies, ops 0xE4 / 0xE5 (field_tile_copy_e4.md, _e5.md) | the map in WRAM; the tilemap only at the next upload | the new metatile's characters once it is uploaded; until then the old ones, which the picture still shows (scene.c, the held chips) |
| doors C0/0D4C, chests C0/1705 | the cell in WRAM + 1, and its four words in VRAM | the new metatile's |
| the tilemap kept from another room, program or edge (field_bg_tilemap.md 7) | words in VRAM that are not this map's (scene.c RingOv) | the word names a character of the VRAM now loaded: that one, whatever map the word came from |
| characters 0-255 of BG1 / BG2 through such a word | -- | nobody's: the sprites' memory |
| the caption plane, op 0x29 (field_caption_plane.md) | BG3's characters `$5000-$51FF` from `$FD:0000`, its tilemap from WRAM | the font's, not the packet's: no id. The host draws that layer from its VRAM image |
| a fight or a menu | BG3's tilemap and characters; the menu, the whole VRAM (C2/94F4) and the reload C0/01A5 all of it again | the location's again after the reload |
| colour animation FD/E39C, op 0x88, fades | the palette page `$7E:2200` | the same art in other colours: the id does not change |

So the identity can only be kept where the *character* is written: for a metatile it would have to be derived from the map, and
is not known for a tilemap's kept word, which is a character's and nothing else.

## 3. The unit

Counted over the 512 locations' maps as the ROM ships them, BG1 and BG2 together. Many locations are parts of one map (197
maps for 512 locations); "camera box" counts only the part each location shows.

| | character, 8x8 | metatile, 16x16 |
|---|---|---|
| distinct, by resource | 19,313 (174 packets) | 17,321 (53 tilesets) |
| distinct, by look | 18,672 | 13,717 |
| pixels of art to draw | 1.24 million | 4.43 million (3.51 without the lookalikes) |
| locations each is in: median, most | 4, 66 | 3, 60 |
| in one location only | 15% (camera box 19%) | 22% (camera box 31%) |
| BG3: distinct by resource, by look | 1,368 (18 packets), 1,203 | 1,258, 1,153 |

- A character is in two metatiles in the median, 179 at most; 15,151 of 19,313 are in more than one. Drawn by the metatile, the
  same piece of wall is drawn again for each.
- 3,798 metatiles mix characters of several packets, or animated ones with still ones: an animated metatile has no single
  picture.
- 3,604 metatiles look the same as another tileset's, and would be drawn twice or matched by content.
- An eight-pixel character alone is not something an artist can draw. Its **packet** is: laid out 16 characters wide, as the ROM
  stores them, it is a sheet of 128 x 64 pixels where trees, windows and furniture stand mostly whole. In 6,257 of the 14,722
  metatiles with four drawn characters the four are a 2x2 square of the sheet; the other metatiles are put together from
  several places.

What a character cannot say: that the same character should look different in two places, or in two rows of colours (2,174 of
them). A picture in the sheet's own colour numbers follows the row by itself, as the figures' do (docs/ART_PACKS.md); one in
colours of its own needs a rule for the rows. A picture for one metatile, over its characters, can be added later without
changing the ids, because the map's cell still says which metatile stands there.

**Chosen** (2026-12-23, by the orchestrating session): the id is the character's, `packet, place`. It is the unit that exists
in VRAM, in the animated tiles and in a word the tilemap kept, so it can be checked pixel by pixel everywhere.

## 4. What the port does

- `src/tile_ids.c`: 768 ids for BG1 / BG2's characters and 256 for BG3's, beside the characters themselves (scene.c, SceneData).
  The id belongs to the character, so a cell never holds one of its own: `CtMapCellId` (map_layers.h) reads it through the cell's
  character. A script's copy, a door, a chest, a held chip or a word of the tilemap changes the cell's character and with it
  the id; there is nothing to forget to update.
- The load gives them from the tileset's list, as C0/0960 and C0/6DCF fill VRAM; the menu's reload gives them again. A DMA over a
  character takes its id away, and FD/E022's gives it the one of the picture at `$7F:src` (a fight's is held a frame with its
  bytes).
- `CtMapLayers.meta` says which metatile of the map a cell is a corner of, for a picture of a whole metatile later; -1 for a word
  of the tilemap's own. It is one store a cell where the grids are built, and costs nothing that can be measured.
- `CT_TILECHECK` (src/tile_ids_check.c) reads each visible cell's character again from the packet its id names, compares each cell
  with its metatile's record, and works the picture out from the packets' characters against the canvas.

Measured, visible cells of the 256x224 view (a cell of every shown layer, once a frame):

| | cells | agree | animated | wrong | no id |
|---|---|---|---|---|---|
| the attract demo, 5,036 field frames | 5,532,734 | 5,532,734 | 9,388 | 0 | 0 |
| the 512 scenes entered cold, 40 frames each | 40,387,201 | 40,365,975 | 116,398 | 0 | 21,226 |

The 21,226: 20,914 of a caption's BG3 (scenes 02E 03C 057 0FC 10E 18E 18F) and 312 of 1BF. Its tileset (25, also 0B0's and 1BE's)
animates four characters from `$7F:6900` and has no entry 6: the bytes are the last location's that had one, and the port does
not follow which that was, nor whether another program wrote there since. No cell of a location without a tileset has an id to
miss: none of its characters is loaded, and the port draws no cell of them.

A fight's era background (D1/ECF3) ships packets of the same table over slots 0-3; the ids go to -1 there. Its packet is known to the
fight's program and could be passed on. Not exercised by any run here.

## 5. Left for the pack's change

Not decided here; the owner will want a say.

- **The file.** (a) One sheet a packet, 128 x 64 at 1x, as in section 3: 174 + 18 files, plus those of the animated tiles. (b) One
  sheet a tileset, its six packets together: 53 files, more of the scene in one picture, but a packet in several tilesets would
  be drawn in each. (c) (a), and a picture of one metatile over it where the artist wants one place to differ.
- **A sheet in colours of its own.** The packet has no palette, and 2,174 characters are shown in more than one row. (a) The game's
  colour numbers only: every row and fade is right by itself, sixteen colours at most. (b) One picture per row used. (c) One
  picture drawn for one named palette row, the others by the nearest colour, as the figures' full-colour pictures follow a
  change of theirs (ART_PACKS.md).

## 6. Not measured

- The counts are the maps' as shipped. What the scripts copy in (ops 0xE4 / 0xE5) comes from the same map's own cells, so it adds
  no resource, but a metatile parked outside the camera box is counted only in the first columns.
- `$7F:6000` holds entry 6 whole (it can be longer than 128 characters); which of its characters each record shows is the FD
  tables' (`$FD:F290 / F310`).
- `CT_TILECHECK` looks at the 256x224 view, not at the widescreen's sides or the extra lines, which are the same cells.
- Whether the port's cells are the cartridge's is the picture checks' to say, not this one's.
