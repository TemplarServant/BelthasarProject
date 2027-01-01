# The widescreen, the scales and the frames between (mods)

Belthasar's widescreen and its "frames between" (60+ fps) are **mods**: player options in the F1 overlay, off by
default, outside the ROM mandate ([DECISIONS.md](DECISIONS.md#2026-10-10-mods-are-outside-the-rom-mandate)). With every
option at its default -- and in every headless run of the suite -- the game is the cartridge's, byte for byte. This page
says what each option draws that the SNES does not, and why. The history of each choice is in
[ROADMAP.md](ROADMAP.md) X2-X14; the owner's decisions are dated there and in [DECISIONS.md](DECISIONS.md).

| Option (F1, Video) | Setting (`ct_settings.ini`) | What it does |
|---|---|---|
| Widescreen 16:9 / 16:10 / 21:9 | `widescreen` | more picture at the sides of the field, the world map, fights and the special sequences |
| Widescreen: The display's | `widescreen=display` | the picture's size from the screen, whole pixels, no border ([below](#the-displays-picture)) |
| Past a room's top and bottom | `extra_lines_past_edge` | with "The display's": what the field's extra lines show past a room's top or bottom -- `sides` (the default: what the sides show past an edge) or `black` ([below](#the-displays-picture)) |
| Steam margins | `steam_margins` | past a room's edge, the strip the Steam release draws there (needs a Steam copy; greyed without one) |
| Scene adjustments | `scene_adjustments` | art direction for the wide picture, scene by scene ([below](#scene-adjustments); greyed without the widescreen) |
| Fill the bottom lines (SNES limits tab) | `fill_bottom_lines` | the field's and the fights' lines 211-223, which the SNES blanks, drawn; the dialogue window, the fight's HUD and its message window lowered in proportion |
| Frames between (60+ fps) | `interpolation` | pictures between two game frames on a faster display |
| Follow the screen's refresh (60 Hz) | `display_sync` | with VSync on a screen within 1.25% of 60 Hz, one game frame for each refresh, the game and its sound at the screen's exact rate ([ROADMAP.md](ROADMAP.md) X14) |
| Scale: Integer, overscan | `scale=overscan` | the next integer scale up, filling the screen's height; only lines the game keeps empty are cut |

## The camera: the Steam release's

The Steam release (2018-2023) is the reference for all widescreen work (the owner, 2026-10-23). Its field node is the
SNES picture scaled into a 16:9 design with the 256 columns centred (the executable, 0x5889D0), and the camera it shows
is **clamped to the room** (0x55A020 at the room's load, applied every frame at 0x589ED6-0x589F7D):

    shown = clamp(the ROM's camera, L * 16 + m, (R + 1) * 16 - 256 - m)

with L / R the scroll mask's first and last columns and m the side's width; a room narrower than the picture is held at
the bounds' midpoint. So the room's edge stands at the wide screen's edge and Crono walks up to it before an exit there
(Leene Square's plaza rear, 1B7, to Gato: the owner, 2026-10-28). Steam's side is ~23.5 px at 16:9 (it shows 192 lines);
the port keeps the 224 lines, so m is the port's own side (71 px at 16:9) and a room up to 398 px wide stands still,
centred, while the ROM's camera moves the view across it. Steam's own exceptions are kept (location numbers only): no
clamp (m = 0) at 06C, 106, 107 and 15B; the right bound at 256 in 1A7 and the left at 1024 in 1EE. The Blackbird's
passages (170, 171) drop the clamp on two Steam state bits not yet mapped to the SNES's RAM: clamped here. A room that
wraps is not clamped. **With the Steam margins drawn, the clamp's room is the room with its margins** (the owner,
2026-11-02: the scene stays centred on the ROM's camera, and the view is held only where the wide screen's edge meets
the extended side's end): L * 16 and (R + 1) * 16 widen to the margins' first and last columns. The margins have 4 to 6
columns a side (64-96 px), so with them the view is centred everywhere but in the 7 px nearest the end of a 64-px
margin: the attract's Dragon Tank (01C, 96 px) and its robots (0E6, 64: a pan from x 0 that the room's clamp held at
x 71 for 140 frames) are centred from their first frame, their left margins shown. Without the margins the room's edge
is the bound, as above. The port keeps the SNES's 224 lines and the ROM's vertical camera: nothing of the Steam release's
phone heritage (its 192-line crop, its own vertical camera) is ported (the owner, 2026-10-23). The ROM's camera and
everything it decides are untouched; `fieldWideViewX` only places the view in the wider picture. (From 2026-10-23 to
2026-10-28 the view stayed in the middle at every room's edge, from a misreading of the node's place.)

## Past a room's edge

What the sides show where the room ends, in order:

1. **The Steam margins** (option on and `ct_wide.dat` present): the Steam release's own strip for that room
   (`Game/field/mapext_bin/mapext_<location>.bin`: four planes plus an optional fifth, drawn with the Steam release's
   tiles in the ROM's palette). Plane 3 is BG2's low layer and scrolls with BG2; planes 2 / 1-0 are BG1's low / high
   layers; the fifth is BG3's: it scrolls with BG3, under every other layer, opaque in the rooms the builder fills,
   and it takes the room's colour math with what lies over or under it: 06B's band is added
   to the planet, as in the room, not drawn over it. There the glow's lowest row gives way to the band, in the margins
   and in the room's own picture (`fieldWideExtGlowEnd`, `CtFieldSceneSetGlowBand`; Steam margins on), as the panorama
   (sequence entry 3) draws it: the dark last row of the glow stood as a pixel's gap between its white line and the
   band (the owner, 2026-12-15). Not the ROM's nor the Steam executable's: a choice of the mod's look.
   The builder's fixed per-location cases are applied when `ct_wide.dat` is written (they live in the Steam executable,
   so `tools/steam_wide.py` reads its tables from `Chrono Trigger.exe` beside the data, checked by SHA-256): cells from
   one of 25 tables on 0x4DFA30's stack instead of the mapext file (plane 3 of 06B and 107; BG3 of 06B -- the Black
   Omen's glow band, which `src/mods/scene_art.c` also draws in the panorama -- 091-095, 09F, 117-11A, 125/126, 15A-15E,
   188-18A, 1A6/1A7, 1C8-1CB, 1D3), plane 3 left out where BG2 is a background (01C, 0AD, 15B, 16A-16E, 179, 188-18B,
   1A6/1A7, 1C1, 1D3, 1D8/1D9, 1DD, 1E1), 16C's priority planes 16 cells right (0x4DEE43), and the Blackbird's BG3
   filled with metatile 0 (0x550190: 16F, 172-177, 1BA-1BD). Left out: the cases the event code switches at run time
   (`[this + 0xBC]`: 050/051, 16F/174/176-178, 1BC/1BD's tables, 1DB), 0AD's priority pass, 1B0's own path. A margin of one cell everywhere (266 of 412 locations: the dark around an
   interior) is a fill and yields to the room's own continuation, or to the backdrop where the
   room itself ends in it (1D1). Page 2 of the BG3 plane, where no sheet stands for it, is the room's own BG3 tiles (091's
   fog). Margins with no cell at all (1D8, 1D9, 1E1) are none; ones shorter than the room (149) repeat their last row. The margins have 4 to 6 columns a side; past them
   (a 16:9 side is 71 px: the fair's 005 has 64) the side goes on as below, never as the room's own layers again.
   The tiles the Steam release added (`cgext*` sheets, 25 locations) were painted with its own recoloured palette
   (`palette_bin/plt<id>.bin`), which the port never draws (the owner, 2026-10-28). `ct_wide.dat` keeps it as a key
   only: where it made two indices one colour that the ROM keeps apart, the index a sheet pixel stands for is read
   where the art meets the room (at the room's edge columns, the room's indices beside a sheet pixel of the same Steam
   colour vote; an index the room itself shows there keeps its own colour -- the art goes on with the room's pixel --
   else the majority wins; `CtFieldSceneBakeExt`). The Black Omen's exterior (06B): the wings past the machine were
   0x2A, 080808 on Steam like the body's 0x5A but the ROM's navy sky; they take the body's 0x6A (000000) -- in the
   field's margins and in the panorama's sides (sequence entry 3, `src/mods/scene_art.c`, the same vote at the machine's edge
   columns). The courtroom (01B): its sheet's 0x5A (101008 on Steam) meets the room's own 0x5A, the floor's navy
   181828, on both planes; by the majority alone BG2's plane took 0x6A (181818), a grey block beside the navy floor
   (the owner, 2026-11-02: the sides the middle's blue).
2. **A background** -- a layer the ROM marks as detached from the camera or scrolling on its own (`$1D35` / `$1D36`,
   from the map header md[1..3]) -- goes on: the Blackbird's clouds (16E), Flea's stars (0AD), Death Peak's snow (104).
   A still backdrop (detached, no speed: the skywalk's 01C sky) is painted for 256 columns and is **mirrored** about the
   view, not repeated (X4b). Four exceptions:
   - a background the room's front layers **cover everywhere** is no sky -- the SNES shows it only through a window: the
     Telepod's warp swirl in 008 (`fieldHiddenBg`). Not so for one the colour math adds to what covers it (1D3's waves), nor
     for a BG3 in front of the room (104's snow, 188's light) unless it is a still picture in a room of one view (15A's shell);
   - **without the Steam margins drawn**, a side where the Steam release draws scenery over the background ends black:
     `kSteamCovers` in `src/app/field_wide.c`, 41 locations, location numbers and sides only, printed by
     `tools/steam_bgcover.py` from a Steam copy (the skywalk past its tower wall, 01C);
   - **with the Steam margins drawn**, such a side ends black past the margins' own columns: a 16:9 side ends inside
     them, a 21:9 one reaches past them, where the skywalk's sky showed again beyond its tower wall (01C);
   - Magus's castle (0A5): its BG2 map begins with 32 flat grey rows over the sky, 5 lines of which show at the top of
     the pan; with the scene adjustments on (below) the sky is drawn 5 lines higher.
3. Otherwise **black**, as the room's own end.

All three are composed by one rule, `fieldPastEdge` and `fieldPastEdgeMath` (`src/app/field_wide.c`): each thing goes on the main
and the sub screen by TM / TS, as in the room, and then takes the frame's colour math -- the domes' fog halved with the void,
a flash's or a tint's fixed colour. The frame's sides, the extra lines, a fight's arena, an art pack's scenery and the frames
between follow it. Check `widescreen-past-the-edge-takes-the-rooms-math`.

Past a world map's own patch see the scene adjustments (1999 A.D.). The world map's sides are composed from the whole world's cells (`CtFrameWorldLand`, frame.h):
the streamed 64-column ring (512 px) is narrower than a 21:9 picture, whose left edge showed the far side of the ring.

The Day of Lavos (1999 A.D.) has two pictures made for 256 columns. The rain of fire takes a random one of them for each
needle (C2/7A0C, C2/7A31): the sides show the same needles and blasts 256 columns on (`owRandomPlacesInSides`), with no
random number and no object more. The static of the record that ends it (C2/7A56) scrolls each line to any place of the
512: such a line is drawn from the streamed cells, which repeat, in the sides too (`CtWorldLineScrambled`). Between
two frames the static, the waves and a sub screen of its own are the drawn frame's, moved (`owRasterCannot`).

The Steam release has no margins for the world maps (they are the SNES's own size) nor for the special sequences but
one (the Epoch's cockpit into Lavos): past the world map's edge, and beside the Black Omen panorama's machinery, the
sides need new art (the owner's to draw; `build/_steamre/wide_art_todo.csv` was the list of sides the margins leave
short at 16:9).

Under mode 7 (the time gauge, the world map screen, the turning map after a defeat by Lavos) the sides are black, and
there are no frames between: the frame itself is shown (disasm/notes/lavos_defeat_map.md).

A margin's tiles stand still where the room's own would animate, but hardly anywhere is there one (counted 2026-12-30 over the
412 locations): three cells, one in 142 and two in 143, and 1ED's surf, which is not drawn from the margins (its BG2 goes on live).

## The other rooms of a map

Many maps pack several rooms with a few empty cells between them, under one scroll mask. The SNES's 256 columns and 211 lines
never reach the next one; the sides, the filled bottom lines and the taller picture did (the prison's cells 047 / 048, the
bridge 01C whose map is drawn four times over, the top of another room under 0D7, 100, 129, 12C). `src/app/field_wide_rooms.c` has
the rooms of those maps as rectangles, and which of them the SNES shows together; the ones the view is not in are left out of
the map's own picture (`CtFieldSceneSetAway`: their cells show the map's empty cell), so everything made from that picture
follows, and the objects standing in them are not drawn past the view. The picture is made again only when the set of rooms
changes; no pixel costs more.

The table is derived, not written by hand: `tools/wide_rooms.py write`, whose text has the rule. A room is a group of touching
cells that are not the empty colour; from every place the lead can stand the ROM's camera gives the views, and another group
those views show by 24 px or more both ways goes with the room. Rooms the SNES does show together stay (07A, 083: the same
neighbours are in the game's own 256 columns a few steps away). With the widescreen or the taller picture on, a border of a
neighbour that the SNES itself shows (under 24 px, at a few places of 047, 0AB, 0EB) is left out too, or it would stand alone in
the picture's middle; with the bottom lines alone on, what the SNES's own view shows of a room by 8 px or more stays.
Checks `wide-rooms-table-is-the-maps`, `wide-rooms-other-rooms-are-left-out`.

## Objects in the sides

The ROM latches and draws an object only inside its camera window (C0/A88D: two tiles past the 256 columns). An object
that is live and stands only in the extra columns is drawn by the widescreen itself, in the picture only: its own
animation stepped by the port's model of the ROM's ticker on a play state of its own, nothing written to the game
(`sidePlay` in `src/app/field_flow.c`; an unlatched object whose sprite cannot reach the view is the sides' -- Crono in the robot
fight). The latch does not draw at once: it writes `$0F01,X` = FF (C0/A902) and the anim drain commits a frame later, or
many frames later when its deadline defers the object, so an object the sides drew stays theirs past the latch until the
ROM's draw list holds it, while its foot is outside the view (the attract's Zombor at 087: the torso a frame, the legs
14). It is drawn by the view's rules: each half at its own OBJ priority (`$0C00,X` / `$0C01,X` bits 4-5), a half of
priority 0 or 1 behind the map while the object stands in the room (`fieldWideObjsDraw`; the Elder of 032 lost his head
behind his sofa before, issue #375). On the world map, an object killed by its own visibility test (C2/78A1: the view plus 16 px -- the new-game
pan's gulls) is drawn on past the 256 columns until it leaves the wide picture: when its script stood on op 0x31 (move +
animate, the gulls' whole flight) a copy of its block takes that op's steps -- its 16.16 velocity and its anim sub-VM,
the flaps and the 30-frame glide at their own dwell (`owGhosts` in host_world.c, world.c `CtWorldGhostStep`); the game's state is not
changed.

Some scripts count on the 256 columns: they place an object just past them and walk it in, or walk it out and hide it there. In
the sides it appeared or vanished in the open. Those scenes have a row each in `src/app/field_wide_scenes.c` (issue #50): the soldiers
of the arrest and the enemies of Heckran's cave and Zenan Bridge come in from the picture's edge; a knight and Ozzie on
the bridge and the figure on Denadoro's ledge walk out of it; Truce Canyon's bird stands there from the start -- until the view has shown its
tile empty, or the fight there removes the object that would show it. Picture only, on
with the widescreen; the scenes and their numbers are in disasm/notes/wide_side_scenes.md.

Two more of the ROM's rules hold there. A sprite of class 3 (`$1201,X` & 3) never goes through the anim drain and keeps frame 0
(C0/47DC -> C0/E12A), as in the view: the Dragon Tank's body has an empty frame in its walk and vanished in the sides for ten
frames as it began to roll. And where the ROM latches the parts of one figure over some frames, the part still the sides' is painted
over the parts already the ROM's when its place in the draw list is there (`sideObjFront`) and it does not reach the 256 columns.

The 256 columns of the wide picture are the map's but where a layer's tilemap holds something else inside the screen: there they take
its cells, as the cartridge does (scene.c `CtFieldSceneSetRingWide`; the Epoch's launch, 0F3, whose shaft is in no map). A column or a row
that is only late at the screen's edge is left out: it would stand in the middle of the wide picture. The sides stay the room's end.

The room of the winged Epoch (1D9) has the sea, which repeats every 256 columns, under a map that holds a second pair of wings beside
the ship. Its row in `kOpenRooms` lets the sea go on at both sides and leaves that part of the front out.

An object a script recolours (op 0x88) keeps its colours past the 256 columns (issue #404). The ROM gives an object an OBJ palette
row as it comes near its picture and takes it back as it leaves (C0/7170, C0/734C), and the sides drew an object without one in its
sheet's colours, so it changed colour at the crossing: a sparkle of Magus's castle, Mt. Woe's two, the Sun Keep's stone in the extra lines. Now the
object keeps the row it last had until it is out of the whole picture (`fieldWideObjRow` in field_flow.c), and one whose own loop recolours it at
every pass has the loop's colours near and far (`fieldWideSceneTint` in field_wide_scenes.c). Section 6 of the same notes.

The figures past the 256 columns take the scene's light and cover one another as in the view (issues #421 and #423): the colour math goes by the
number of the palette row they had or would get (`fieldWideObjPal`), and they are painted in the order the ROM's draw list would have them (`fieldWidePaintKey`). Section 7.

A dialogue box covers the middle's 256 columns, and what stands beside it stays. On the cartridge channel 4 takes the sprites
off the box's lines, whole lines, for the box is as wide as the picture there; in the widescreen those lines lose them under the
box alone (`CT_OBJ_OFF_BOX`, field_fill.c; check `wide-box-keeps-what-stands-beside-it`).

## The special sequences and fights

The `$C3` stages (the race, the panoramas, the ending) draw their sides from their own layers at their own scroll
(`seq_pic.c`, `g_seqPicWideSide`); a stage's scene layer whose map is one screen wide is left out of the sides instead
of repeated (`g_seqPicWideSkip`: the Black Omen panorama's machinery). A fight's arena is composed as wide as the
picture round the battle's own 256 view, its colour math and the HUD's bands by line (`CtBattleLinesFill`). An effect whose
picture covers BG3 from side to side (the Flare's fire, a flood) goes on in the sides as its own mirror. One that scatters
figures over the screen (Antipode 3's discs, Fire 2's blasts) scatters more past it, by the same life, pace and spacing and at places
of their own (`src/core/battle/battle_fxscatter.c`; battle_effect_orbit.md sec. 14). Any other figure (a bolt, a tail) shows once: clear of the
edge it is not repeated, cut by the edge it goes on alone, and a ring that closes at the edge is whole (`src/core/battle/battle_fxpic.c`; checks
`wide-battle-fx-scatter-spreads-over-the-sides`, `wide-battle-fx-flare-reaches-the-sides`). A figure the effect's program has placed or
moved (Frog Squash's frog, an iceberg) stands in one place and is drawn once (disasm/notes/battle_effect_orbit.md sec. 13). An effect's shape goes on in the sides with its own edges: a window's
edge is a byte, cut at the view's columns 0 and 255, so the ops whose shapes go past them -- the circles of op 8B (Aura
Whirl's ring, the Flare's disc) and the half-planes of op 97 (Lightning 2's beams) -- keep the edges before the cut for
the sides alone (`s_fxSide`, `btFxSideEdges`; check `wide-battle-fx-shapes-keep-their-form-in-the-sides`). A polygon's corners are
bytes the ROM keeps inside its screen (CD/1B42: x 08..F8), so one that leaves it ends there on an upright side: the two edges that meet
that side go on (`btFxPolySides`: a cone widens, Falcon Hit's trail stays level). The display's
taller picture closes them above line 0 and under line 223 the same way (`s_fxAbove`, `s_fxBelow`). A line filled
without a shape (a flash) still takes the view's nearest column, so it covers the sides. The lines beside the battle windows
take the registers of the nearest arena row, but the colour ramp their own line's: read on from that row under the arena, back
from the line over it (`btFxBandRow`; check `wide-battle-fx-colours-beside-the-windows-at-the-top`). The ramp goes on
past its table's end too: under the bottom windows and past the picture's first and last line. A circle the game stops
growing at the limit of its own screen goes on, at its pace and as thick, until it has left the wide picture -- Aura Whirl's
ring, Slurp Kiss, Ice 2, Fire 2, Cure Wave (`src/core/battle/battle_fxwide.c`; battle_fx_program_census.md, "A circle past the game's own
screen"; check `wide-battle-fx-ring-leaves-the-picture`); it is faster than the game's when the effect would end first. The
frames between hold a shape as they hold every effect of a fight: it moves once a game frame. The fight's sprites are the game's
OAM entries; the part of one past the view's 256 columns is drawn in the sides (`battleSideSprites`, field_bcompose.c), under
the arena's priority tiles and the line's effect there, at the place the compose worked out and not the entry's bytes, by which a figure
thrown over the top came in again below (`CtFramePiece` atX / atY). The black past a room goes to white with the arena's palettes in a
flash (`fieldFightDark`), as the effects are drawn over it too (check `wide-battle-fx-goes-on-past-the-games-screen`). An effect's object wholly past the screen is drawn there too
(`CT_PIECE_PAST`); a fighter's the game leaves out of OAM, wholly past the screen, is not
(check `wide-battle-sprites-past-the-view-are-drawn-whole`). A flee's mosaic covers the
arena beside the HUD, on the rows a lowered box
leaves and on the extra lines with the block grid of the nearest arena row (battle_flee.md sec. 13)
(`src/core/battle/battle_effects.c`; the dual and triple
techs, the enemies' techs and the row shakes were surveyed 2026-12-13: ROADMAP X5). A line record that
moves the arena (a shake, a wave) shows the tilemap's own cells past the view (scene.c RingOv); in the wide fight they
are kept only on the side the lines move the view towards, as the other side's are columns the tilemap has not streamed
for this camera (087's shake after the Ice Sword: the bridge's far end, a stripe beside the view).

## Scene adjustments

A mod of its own (`[video] scene_adjustments`, settings.h `sceneAdjust`, off by default, greyed without the widescreen):
art direction for the wide picture, scene by scene, where what the sides show by the rules above is wrong for the scene.

- **1999 A.D.'s world map (world 7, the attract's Day of Lavos):** its map is a patch of the world round Truce and
  Guardia (74 x 70 blocks; the rest of its grids empty -- VGMaps' rip is the same patch, and the Steam release has no
  world-map margins), and the camera stops at the patch's edge, where the sides were black. Past it they show another
  era's geography -- 600 A.D.'s by default (world 1's block grids from ct_assets.dat; the owner, 2026-10-26: it was
  1000 A.D.'s), or the era the map editor's Fill menu picks -- drawn with 1999's own blocks, tiles and colours (most of
  the terrain's blocks are the same in every era; a block only the fill era has draws as 1999's block of that number);
  where the patch was redrawn the coast does not join yet (the owner adjusts it later). `CtWorldLandBlocks`'s
  `ext`.
  **The map editor** paints those cells: `python tools/map_editor.py` (RPG Maker style: a block palette, the map with
  zoom and scrolling, BG2 ground / BG1 overlay, pencil, rectangle, fill, erase -- nothing on BG1, the open sea on BG2 --, restore -- back to the fill era's block --, pick, the Fill menu (the era past the patch),
  undo, the patch's border; the ROM's patch is locked). It draws from the player's ct_assets.dat and saves block
  numbers and the fill era only to `ct_mapedits.dat` (version 2: a fill table of 8 bytes, one per world, after the
  count; version 1 files keep the default) (CT_MAPEDITS, else the working folder, else the executable's), which Belthasar
  reads every 60 frames: paint with the game open and the sides follow (`owExtGrids` in `src/app/host_world.c`).
- **Magus's castle (0A5):** the sky is drawn 5 lines higher for the whole visit (BG2's offset in the picture only,
  `fieldWideBg2Dy`), so the pan ends with the band of flat grey over it just above the screen (the owner, 2026-10-24).
- **The trial's public (01B):** the Steam margins hold one still picture of it, so it sat frozen beside the room's own when
  that one moves. `src/app/field_wide_crowd.c` makes the other picture at run time from the margins' own pixels: a table of the
  heads' outlines, from the back to the front, each with the room's tile record it follows (`$05B0`) and how far it goes down
  (1 or 2 px) while that record's characters are not the ones it rests on. What a head uncovers takes the pixel over it. The
  heads that go on inside the room, whose half there stands still, stand still too. The pixels are remade only when a record
  steps, and only in a location the table names. Check `wide-crowd-moves-with-the-rooms`.
- **The Dragon Tank's bridge (01C):** the tank waits 96 px short of its place, past the 256 columns, and the sides showed it over
  the tower's door and wall. Its picture (three objects) waits 68 px short instead (the owner's choice, from pictures): the head
  stands clear of the tower's wall and the body still comes out of the door. It rolls those 68 px while the game's tank rolls its
  96; from its stop on it is the ROM's. It is told from the frame alone, so F9 or `--loadstate` in the middle finds it. The picture is drawn whole at that place,
  in the view too, and the ROM's own sprites of the three are left out meanwhile (`WideScenePic.whole`). `SIDE_AHEAD` in
  `src/app/field_wide_scenes.c`; the attract's tank, which stands elsewhere, is as it was. Check `wide-scenes-stand-whole`.
- **The machine rising over the planet (sequence entry 3: `FF 23` after the Blackbird, `FF 63` in the attract):** its
  layers are one screen wide, so past the 256 the red moon stood three times and the planet repeated. The sides' sky
  rows take the moonless column and the planet is mirrored about the screen's edge (`src/mods/scene_art.c`, the stage's
  `g_seqPicArt`). Room for new art of the machine's own past its edge is there (stamps of its layer by place, cut at run
  time from the player's VRAM, and new pixels: `src/art/entry3_sides.h`, generated by `tools/scene_art_entry3.py`; no ROM
  pixel in it) -- none is drawn yet.

## The Steam release's art for a special scene

The machine rising over the planet (sequence entry 3) draws its BG1 -- and through BG2, above line 70, the sky's glow --
from the field location where the story calls `FF 23`, 06B, whose Steam margins (`mapext_107`) are cells of three sheets
of tiles that release drew for it (`cgext107_0`-`2`, pages 2-4): plane 2 the wings' pointed ends past the machine (80
px a side, BG1's low layer), plane 0 the glow (the field's rows 3-4), plane 3 the planet (BG2). With the Steam margins
on, the stage's sides draw them (`CtSceneArtEntry3Set`, the attract's 1B1 too: the same machine). The planet is round
there: the glow bends down towards the sides, laid at the sky rows' own place on every line (the line plus the sky
lines' V scroll). Under it lies the air's band, 06B's BG3 plane (the table the Steam executable draws into BG3 for 06B:
plane 0's cells two pages on, `cgext107_2`, and the next tile row under them; palette 1's 1-3 -- the stage's
own CGRAM 0x11-0x13, the same colours), ADDED to the planet under it: the Steam capture's light blue under the glow's
white line is exactly band + planet ((65,82,115) + (8,56,112) = its (73,138,227)). The band runs ~5 px past the glow's
cells into the sheet's next tile row, the table's row 5. The art has no
cells over the 256, so the band goes on under the middle's own glow with the art's innermost column's profile (its 5 rows
from the glow's lowest), from each column's lowest glow row: the middle's glow bends too (74 at the edges, 70 in the
middle) and meets the art's at 74, so the band is one across the picture (the owner, 2026-10-25). The glow's lowest row
-- a dark one under its white line -- gives way to the band, which lies under it there too: drawn, it stood as a pixel's
gap between the white and the band (the owner). On a sky line (above the switch) the band is added to the planet as it
would lie there (the planet's map at the planet lines' V scroll), not to the night's black. Past the art's own 96
columns (a 21:9 side is 133) the bend goes on along the planet's limb: the glow's lowest row, the middle's and the
art's, lies on one curve (70 in the middle, 74 at the 256, 78 at 76 columns out), fitted each frame as q0 + q2 (x -
127.5)^2; from ~80 columns out the art's cells cut the glow's lowest rows (they stay at row 79, a flat edge that made
21:9 run on flat -- the owner, 2026-10-25), so past the art's last uncut column a column is that column lowered by the
curve. 16:9 (71 columns a side) never reaches the cut and is unchanged. The middle's glow starts at its map's row 6 in
every column while its lowest row bends, so in the flash (which whitens its dark top rows) it stood as a flat block over
the sides' curve: its rows above its lowest row less the art's glow thickness are the sky, and its top bends with the
bottom and meets the art's at the 256 (the owner, 2026-10-25). The stage cuts the sky's map at line 70
(HDMA channel 3), the glow's last rows with it; the Steam release shows the field 06B, the glow whole, and its art is
drawn against that -- so with the sides drawn the glow's rows go on below the switch line, the middle's too, one band as
on Steam (the owner's reference, a Steam 16:9 capture, 2026-10-25). Below it the planet is the stage's own, mirrored
about the screen's edge: the art's planet (plane 3) is new art that never joins the stage's clouds. The art's sky sits on
a palette row the stage never fades (2:10); it takes the stage's row of the same colour (4:15), so the sides fade and
flash with the middle. The sky's
rows of the room's own metatiles keep the rules above (one moon).

Both `FF 23` and the attract's `FF 63` move the machine with mode 2's offset per tile: a triangle wave of 32 entries
in BG3's map that the stage scrolls through BG3's H scroll. Past the screen's edge the sides read the same row on, at
their columns' place in that map (it wraps at 32 entries, as in the middle; `optSide` in `src/render/seq_pic.c`, only while a
stage's art draws its sides), so the wave travels through the sides with the middle. (Before 2026-10-25 they carried
the line through the two edge entries on, which ran off the triangle: the sides jumped and stretched, the owner.) (Until 2026-10-25 this
document said the Steam release had no art for the scene: its `Game/special` folder has none, the margins of 06B do.)

## The special scenes past their 256

A native `$C3` stage's sides show its layers at their own place past the screen's edge (`seq_pic.c`). A layer drawn as one
screen -- a scene, not a background -- would show the same picture again in each side, so per stage (`stageWideBegin` in
`src/app/field_scene.c`, `g_seqPicWideSkip` / `g_seqPicWideSkipModes`):

- **the race** (and the attract's): its road, ground and mountains are made to wrap -- they go on;
- **entry 4, Lavos falls**: mode 7 and the stars -- the sides are space (the stars are sprites, the middle's only);
- **entry 7, the Day of Lavos**: the planet (BG1) and "BUT... THE FUTURE REFUSED TO CHANGE." stay out -- they stood three
  times;
- **entry 6, the Epoch into Lavos**: the cockpit's dashboard (BG1 in mode 1 on the lower lines) stays out and the sides
  there are black; with the Steam margins on, the Steam release's cockpit walls stand beside it (its
  `into_lavos/40_kokscr_ext.png`, drawn at twice the SNES's resolution: `tools/steam_wide.py` halves it into
  `ct_wide.dat`'s `SPCL` section; the walls 96 x 80 pixels a side on the picture's bottom, their canopy meeting the
  dashboard's edge at row 168; drawn in their own colours, under the scene's colour math and brightness);
- **the endings** (`FF 2A` / `2B` / `2E` / `2F`): the world in mode 7 and the clouds in mode 1 go on; in mode 4 the
  planet (BG1) and the credits (BG2) stay out -- "The End" stood three times;
- **the developers' room's ending** (`FF 2D`): "The End" (BG1) and the names (BG3), both in mode 1, stay out; its stars are
  sprites, so the sides are black;
- **entry 3**: above.

- **the gate warp**: its rays are sprites on the sub screen, a 256-column texture. Repeated, they folded back at the
  screen's edges; so the 65 rays are drawn again, each going on along its own direction to the picture's corner
  (`CtGwarpTunnel`; inside the screen they are the sprites' own pixels). The colour's step has run down to about 0 at the
  screen's edge and stops there: turned back, as the program's arithmetic has it, every ray ends on one colour and the sides
  blink. The disc's window is no curtain at its last radius, and between two frames it is a circle of the radius between.

The other stages' sprites on the sub screen are text and objects (the credits, entry 7's line): not repeated.

## Fill the bottom lines

The SNES's V-IRQ blanks lines 211-223 of the field and of fights (old TVs hid them). The option draws them. The SNES
shows the row `camy + 1` on line 0, so with the ROM's camera at a room's bottom the last line is one row past the room
(the next room, or the map wrapping to its top). In the field the option holds the picture's origin there instead: the
room's last row stays on line 223, and the camera's last pixel down moves the objects on the screen, not the picture
(2026-10-25; until then the line repeated the room's last row, which read as a doubled line). A fight there holds it the
same way (its arena is the field's picture at the camera it began on), and an effect goes on over the lines so shown above the
SNES's first (`battleRaisedLine`, field_bcompose.c; check `wide-battle-fx-crosses-the-views-first-and-last-line`); held to the SNES's origin, the picture went up a
line as the fight began and down as it ended (the owner, 2026-10-25).
What the ROM places on the screen in the field moves with the held picture too: the iris's and the colour window's rows
(`fillWinRowsHold`; the gate's iris stood a line above its gate). A lowered text box leaves the top of its band to the
picture, and channel 5's table gives those lines the box's window (one word for the whole box, which takes BG1/BG2 off
the line): with the option on they take the line's own word of the iris buffer (`fieldCh5Rows`), so the gate's BG3
swirl no longer shows as a strip right across the screen above the box (scene 8, the owner, 2026-10-25; seen
2026-10-26, check `options-fill-bottom-lines-window-rows-follow-the-picture`).
In a fight the lines a lowered window leaves take the registers of the nearest arena line, except what an effect writes a
line at a time, which goes on from that line's record: a circle's edges (the ROM draws them on those lines too, under the
window: CD/35A5, down to line DE), BG3's wave and the colour ramp, whose 32 and 96 records come round again (`btFxRecOn`,
check `options-fill-bottom-lines-effect-circle-closes`).
With the fight's windows at the top the option's lines 212-223 are the arena's, and no table reaches them: all nine end
after line 211. They go on from line 211's records by the same rule, in the middle, at the widescreen's sides and in the
taller picture; what the ROM writes only down to 211 (BG3's scroll in the line buffers) holds there. The programs that draw
a window's edges also stop below the console's last line: op B2 carries 216 of the 224 lines from one buffer to the other,
and a circle's placer, with the top clipped too, trims r - cy rows more than line DE asks (CD/35E1). The port keeps what
they leave out (`s_fxBelow`) for these lines alone; the game's own memory is as the ROM leaves it.

## The overscan scale

An exact integer scale of the 224 lines leaves a border on most displays: 1080 lines hold 4 x 224 = 896, so 92 lines
stay black above and below (GitHub issue #9). The overscan scale takes the next factor up, k = ceil(height / 224), and
cuts what does not fit, as an old TV's border hid it -- but only lines the game never uses: first up to 13 at the bottom
(211-223, the strip the field's and the fights' V-IRQ blanks; in a menu, the last rows of its stone frame), then up to 8
at the top (above line 8, the dialogue window's top place, TB_TOPY). The sides lose whole widescreen columns, never the
256 in the middle. More to cut than that and the scale is the plain integer one, with its border (`hostDstRect`):

| Display | Factor | Cut (SNES lines) |
|---|---|---|
| 1920 x 1080, 3840 x 2160 | 5x, 10x | 8 at the bottom; 16:9's 398 columns lose 7 a side |
| 2560 x 1440 | 7x | 13 at the bottom, 6 at the top (3 pixels left black) |
| 1280 x 720, 1280 x 800 | 3x | none: 4x would cut 44 / 24 lines, so the integer scale |

The cut is whole lines and columns, so each backend crops the picture's own pixels (the Vulkan blit now cuts its
source instead of squeezing a rectangle past the screen). With "Fill the bottom lines" the boxes move down only as far as
the lines still shown (`fillBoxDyOf`: 13 less the bottom cut), so the dialogue window ends on the last line on the
screen (1080p: 5 lines down instead of 13). Without it, 1080p still shows the 5 lines of the bottom strip the SNES leaves
black. The overscan scale is the first step of the picture at any resolution (ROADMAP X13); "The display's" picture, below, shows more
lines instead of cutting them.

## The display's picture

`widescreen=display` ("The display's" in the F1 overlay's Widescreen list; the first step of R1,
[ROADMAP.md](ROADMAP.md#the-picture-at-any-resolution-x13)). The picture takes its size in SNES pixels from the screen:
the largest whole factor k that fits 224 lines, then W = width / k columns (even) and H = height / k lines, shown at k
with square, whole pixels and no border.

| Screen | k | Picture |
|---|---|---|
| 1920 x 1080 | 4 | 480 x 270 |
| 2560 x 1440, 3840 x 2160 | 6, 9 | 426 x 240 |
| 1280 x 800 | 3 | 426 x 266 |
| 1280 x 720 | 3 | 426 x 240 |

The columns are the widescreen's, by its rules (everything above). The scale and aspect options do not apply to it. In
a window the picture follows the window's size; in one taller than wide the width decides k and the picture stops at 448
lines, twice the game's, black above and below it. (`tools/display_pic_cmp.py`, the check
`display-picture-size-follows-the-screen`.)

**The field's extra lines** (R2, 2026-12-13; `fieldTallRows`, `fieldTallViewY` in `src/app/field_tall.c`). The lines above and
below the game's 224 show the room's map there, by the sides' rules turned vertical:

- *The camera.* The view stands in the picture as the sides' camera stands it ([above](#the-camera-the-steam-releases)),
  vertically: centred on the ROM's camera, the picture held inside the room's vertical scroll mask, so a room's top and
  bottom stand at the screen's edges; a room shorter than the picture is held at its middle. The ROM's camera is
  untouched; the boxes keep their own place in the picture (R5, below).
- *Inside the room* the lines are the baked map (its layers as composed); past its left or right edge what the sides
  show there; past its top or bottom the same (a background that goes on, else black) or black, the option
  `extra_lines_past_edge` -- the sides' rule by default, the recommended answer to the owner's open question
  ([ROADMAP.md](ROADMAP.md#the-picture-at-any-resolution-x13), open decision 1).
- *The view's lines 211-223* are drawn, as "Fill the bottom lines" draws them, with its hold at a room's bottom: the
  V-IRQ's blank would cut a black band between the view and the lines below it.
- *The objects* (R3, 2026-12-13; `fieldTallSprites`): drawn over the extra lines from the sprite sheets, picture only, as
  the sides draw the objects past the view. An object the ROM draws this frame shows the frame the view shows, so a
  sprite crossing the view's edge goes on whole; one outside the ROM's window (C0/A88D latches only near the view) is
  animated by its own playback, and nothing is written -- or, where it stands beside the view too, shows the frame the
  sides show. Until it latches it has no palette row of its own (C0/71BC allocates it then), so it takes its sheet's
  colours (`tools/wide_sides_cmp.py corner`), and after it leaves the window the ones it last had, as in the sides (`fieldWideObjRow`). One
  whose own loop recolours it at every pass, the Sun Keep's stone, has the loop's colours before and after (`fieldWideSceneTint`;
  `tools/wide_side_colours_cmp.py stone near`). An object no script has placed yet is not drawn. Its halves' priorities ($0C00 / $0C01) meet the map as in the
  view: a priority-0/1 half under BG1/BG2 where the bake's level says so, BG1/BG2's priority tiles and BG3's
  priority-1 pixels over a sprite unless a priority-3 half is in front. `CT_TALL_NOOBJ` (measurement) leaves them out.
- *The per-line effects* (R4, 2026-12-13): each extra line takes the entry of the game's line nearest to it, as the
  sides take the nearest column's. The iris and window 1 (BG1/BG2, BG3): the window's picture inside its nearest line's
  span, so the iris goes on as a band of the same width; the colour window and its math: the nearest line's span, on
  the map's pixels and the objects over them (none past a room's edge); BG3's line scroll: the scene's table extended
  past 224 (`CtFieldSceneSetBg3Rows`, up to 448 lines), so a wave goes on; the wipe's curtain: its nearest line's
  columns. The windows' rows are the 256 view's and BG3's mask the whole picture's, so `fieldTallRows` works at the picture's
  width with the view's place in it (`g_fw`, `g_fx`; check `display-extra-lines-take-the-windows-of-the-picture`). The
  objects there meet the map as the window leaves it (`CtFrameWindows.line`, `tallCover`): the priority tiles window 1 takes
  off do not cover them, and the disc's backdrop does where the main screen has no OBJ (`fieldBg3WindowBare`; check
  `display-extra-lines-figures-meet-the-windows`).
  `CT_TALL_NOFX` (measurement) draws the extra lines without these rules.
- *The boxes* (R5, 2026-12-13; `fieldTallBoxPlace`): the dialogue window and the choice box stand in proportion of the
  taller picture, as "Fill the bottom lines" places them in 224 (`fillBoxDyOf`): a box at line `top` of the 211 lines a
  box shares, `h` lines tall, goes to row top + (H - 211) x top / (211 - h) -- the top window (line 8) at row 12 of 270,
  the bottom one (131-210) on the picture's last line. It is drawn at its own lines and taken out of the view
  (`fillBoxEnd`: its band's rows whole, as drawCtWindow marks them, and what else it changed), the view's lines put
  back -- the world under it shows -- and its lines take the picture's window and OBJ lines (the box's own words on
  channels 4 and 5 hide the world only under the box). At the screen's middle, with the frame's brightness; the frames
  between keep it. `CT_TALL_NOBOX` (measurement) leaves the box at the SNES's lines.
- *The world map* (R6, 2026-12-14; `fieldTallWorldRows`): the map's rows above and below the view, composed by the
  world's own pass with the picture moved by the band's lines (`CtFrameWorldView.y0`): the map's tiles from a tilemap
  built round the moved camera, each per-line table (HDMA scroll, the windows, the fixed colour) at its nearest view
  line, the objects from their uncut pieces (never from OAM past the view: a parked entry would show). The world wraps,
  so the view stands in the picture's middle. The era placard, screen-fixed at the bottom left, keeps its place against
  the picture's bottom edge as the widescreen keeps it against the left one (`CtFrameWorldObjs.placardDy`); its row does not wrap at 256
  lines as an OAM entry's does, and the lines outside the view draw the uncut pieces at 256 columns too (issue #446, check
  `display-extra-lines-world-map-in-a-tall-window`). A piece wholly above or below the view is not recorded, so it is not drawn. Not under the mode-7
  pictures (the time gauge, the world map screen, a script's BGMODE 7) nor the menu's shell: black there. `CT_TALL_NOWORLD` (measurement)
  leaves the world's bands black.
- *The fights* (R6, 2026-12-14): the arena is the room's map, so its extra lines are drawn as the field's
  (`fieldTallRows`) at the fight's camera, the view placed as in the field (`fieldTallViewY`, with the fill's hold on the
  room's last row: `bRaise`), each band shaken with its nearest arena row's scroll, at the fight's brightness ($2100).
  The HUD strip and the message window are R5's boxes (several a frame: `g_tallBoxN`; a fight's box rows are the whole
  rows it drew, `g_bBoxRow`) placed in proportion, and the lines they leave take the nearest arena line's effects
  (`fillBoxArenaRows`). No fighter is drawn in the bands (the battle's sprites are the view's
  there). A fight's own effects (a spell's window, its colour math, BG3's fire) go on into the bands as into the sides: a line's
  registers are counted on from the arena row nearest the edge (`btFxPastTake`: the colour ramp's 96 records go round, so Aura
  Whirl's bands go on; `CtBattleFxBandLine`), BG3 mirrored at
  the screen's edge where its map has nothing past it, the crit flash over them; `CT_TALL_NOFX` leaves them out. That
  compose runs for a taller picture 256 columns wide too (a window taller than wide, issue #446; check
  `display-extra-lines-fight-in-a-tall-window`). `CT_TALL_NOBATTLE` (measurement) leaves a fight's bands black.
- *The special sequences* (R6, 2026-12-14): a native stage's picture (seq_pic.c: the race, the endings, entries 3-7)
  draws its extra lines as it draws the sides: above line 1 and below line 224 each BG layer at its own place past the
  screen's top and bottom, under the nearest line's registers (its scroll, mode 7's matrix at the line, the windows, the
  colour math, the brightness: what an HDMA table set for that line), no sprite (`g_seqPicTallTop`/`g_seqPicTallOut`).
  The layers a stage leaves out of the sides (its one-screen scene layers, `g_seqPicWideSkip`) are left out there too; a
  background layer whose map is 32 tile rows repeats past 256 lines, as it repeats past 256 columns in the sides. The
  stage's own V-IRQ blank (entry 5's, line 211) runs on below. `CT_TALL_NOSTAGE` (measurement) leaves them black.
- *The title* (R6, 2026-12-14): the host draws the title itself (`CtTitleIntroRenderTall`), so its taller picture is
  drawn there: mode 7's plane (the pendulum, the clock) goes on past the screen's top and bottom, each extra line under its
  nearest line's registers, unwrapped; no sprite; the tiled modes (the logo) stay black there, as past the sides.
  `CT_TALL_NOTITLE` (measurement) leaves the bands black.
- *The gate warp* (R6, 2026-12-14): its native picture (seq_gwarp.c) takes the sides and the extra lines as the other
  stages do; the tunnel goes on into both (`g_seqPicTunnel`), in the extra lines at mode 7's own scale for them and with the
  disc's own edges. `CT_TALL_NOSTAGE` leaves its bands black.
- *Not yet:* the menus (black above and below). The frames between
  draw the extra lines at the game frame's place.

(`tools/display_tall_cmp.py`, the check `display-extra-lines-show-the-room`.)

## The frames between

On a display faster than 60 Hz, Belthasar draws pictures between two game frames at `t` (0-256): the field natively
from its layers (`fieldnative.c`), the world map natively (`owRasterNative`), a sequence stage (checked on the gate warp and
the attract's race and panorama, the Blackbird and the Epoch with their art past the edge) from its compositor's record of each line (`seq_pic.c` `CtSeqPicBetween`; a stage frame it does not
redraw byte for byte at t = 256 is shown still, check with `CT_SEQBETWEENCHECK`), anything else by reprojecting the
frame's owners (`motion.c` `CtMotRaster`). Every moving thing is placed at a **continuous place** fitted over the last 32 frames
(`CtMotFit`): the camera, each object, each self-scrolling layer -- so a pan of 0.75 px a frame (the Blackbird) moves
0.75 px a frame instead of 1, 1, 1, 0.

What the field composes over the layers is redrawn too: the iris, the window over BG3, the colour window, the caption plane, and the
scene's light over the figures (`CtFieldNativeFx`; `tools/native_fx_check.py`).

- **The rate comes from the engine where it keeps one** (`CtMotEngine`, 2026-10-24). The field's camera carries the
  remainder C0/92CA leaves in `$1D3B/$1D3C` (sixteenths, cut toward zero) and every object its 12.4 words
  `$1800/$1880,X`; a frame's rate is their step, used whenever the drawn place stepped as their whole part did. The
  fit over the history is the fallback (the layers, the overworld, the fight, a picture held behind its camera).
  Measured on the attract (`CT_MOTFITTRACE=2`, against `CT_MOTENGINE=0`): the frames whose shown step is off the
  engine's by more than 0.1 px fall from 71% to 10% for the objects (mean 0.30 -> 0.04 px) and from 6.5% to 0.6% for
  the camera; what remains is the trailing rule re-phasing a motion's first frames.

- A continuous place **trails** the drawn one (never past it): an object that stops -- at a wall -- reaches the drawn
  place and stays.
- A fit needs two steps and a steady slope; with none it goes on at the last frames' mean rate from where it was, and
  settles on the drawn place when the motion is whole pixels a frame. It never jumps.
- A layer whose offset is the same all along the history moves exactly with the camera; one held to the screen stays
  there; a parallax that only steps when the camera moves stops with it.
- A layer that moves on its own while the camera moves the other way (the 1000 A.D. intro's clouds, 1F0: the camera
  climbing a pixel every 4 frames, the clouds' drift going down one every 8) is no steady line on the map; its own
  offset is, so it is placed at its offset's continuous place plus the camera's.
- The Steam margins are world pixels (`CtMotFrame.world`): plane 3 at BG2's place at `t`, the rest at the camera's. Where
  a figure stands past the room's edge, over their low layers, the frame keeps the margin's own colour under it
  (`CT_MOT_UNDER`, `CtMotFrame.under`), so the figure is drawn whole at `t` and the margin where it leaves; under the high
  layer it is hidden (`CT_MOT_HIGH`), as in the frame. In 06B the glow's lowest row is the band's here too
  (`CtMotFrame.glow`). Check `field-native-frames-between-over-the-steam-margins`, with a margins file of its own.
- A margin's column the camera has just carried out of the picture is in the last frame alone, so the native drawer reads it
  there (`CtMotFrame.shown`, `lastMargin`). Taken from the new frame's nearest column it was a room pixel's place, and the
  picture's outer column showed the backdrop or black for one frame.
- A fight's arena is one still picture in its record (`CtMotFrame.own` BG1): the fighters are reprojected over it. When it is
  exactly the map as its layers make it, `battleArenaPublish` hands over its layers (`CtMotFrame.arena`) and `CtMotRaster`
  draws the arena again with BG2 / BG3 at their places at `t`, the sides past the room's edge included (`battleSidePixel`,
  the same as the frame's): the fog of 0D7 glides in the fight as in the room. An effect, a flash, a shake, a mosaic, a
  window on the arena or an art pack's scenery leaves it still, as composed. Cost, measured at 4x and 398 columns on one PC: 1.4 ms
  a picture against 0.2 (the field's drawer: 2.4). Check `frames-between-margins-leaving-and-a-fights-fog`.
- `CT_NATIVECHECK=1` grades the drawers at the frame's whole places (`g_ctMotNoFrac`): the native picture at t = 256
  equals the composed frame, 0 px, through the attract, widescreen included.

## Getting the Steam margins

The setup ([ROM.md](ROM.md)) looks for an installed Steam copy of Chrono Trigger (the Steam registry key and
`libraryfolders.vdf` on Windows, `~/.steam` / `~/.local/share/Steam` / the Flatpak's on Linux,
`~/Library/Application Support/Steam` on macOS, `CT_STEAM_DIR` to name one) and, when it finds one, writes `ct_wide.dat` beside the game's data with `tools/steam_wide.py`. Without one the step
says so and the option stays greyed in F1. By hand:

    python tools/steam_wide.py ["<Steam's Chrono Trigger folder>"] [-o ct_wide.dat]
    python tools/steam_wide.py --find

A file from another version is not read (the header's version, `src/mods/widext.c`). With the option and the widescreen on the game
says so over the picture at the start, once, with how to make it again (`hostMarginsNotice`, check `old-steam-margins-file-is-said`).
`ct_wide.dat` holds data from the player's own purchase: it is made on the player's machine, never committed or
shipped (`.gitignore` `*.dat`). The reader of the Steam archive follows GitExl/CTViewer (MIT). The tree holds only the
reader and facts derived from an analysis (the 41 locations of `kSteamCovers`); publishing them is the owner's decision
(2026-10-24).

## Tools

| Tool | What |
|---|---|
| `tools/steam_wide.py` | the Steam copy's margins -> `ct_wide.dat` (`--find`: where the copy is; `--list`: the locations) |
| `tools/steam_bgcover.py` | per room and side, whether the Steam release draws over the background: kSteamCovers' lines |
| `tools/wide_rooms.py` | the separate rooms of each map -> the table in `src/app/field_wide_rooms.c` (checks `wide-rooms-*`) |
| `tools/widescreen_check.py` | the 16:9 picture's middle against the 256 one (check `options-widescreen-view-equals-the-256-picture`) |
| `tools/wide_attract_087_cmp.py` | the attract's Zombor at 16:9: his entry by the left side and the fight's shake beside the view (check `wide-attract-087-zombor-side-hold-and-shake-margin`) |
| `tools/wide_fx_cmp.py` | a battle effect's layer at 16:9: does it reach the sides or stop at the view (check `wide-battle-fx-flare-reaches-the-sides`); `edges`: does a shape keep its form there (check `wide-battle-fx-shapes-keep-their-form-in-the-sides`); `hud`: the colours beside the windows at the top; `sprites`: a fighter past the view (checks `wide-battle-fx-colours-beside-the-windows-at-the-top`, `wide-battle-sprites-past-the-view-are-drawn-whole`); `joins`: an effect over the view's first and last lines (check `wide-battle-fx-crosses-the-views-first-and-last-line`) |
| `tools/wide_sides_cmp.py` | the sides by the view's rules: an off-view object's priorities, an effect's figure drawn once, a flee's mosaic beside the HUD and past the view (checks `wide-side-object-keeps-its-halves-priorities`, `wide-battle-fx-figure-is-drawn-once`, `wide-flee-mosaic-covers-the-mods-arena`) |
| `tools/wide_side_scenes_cmp.py` | the scenes adjusted one by one: no pop beside the view, and the game the same with the option off (checks `wide-side-scenes-*`); the Dragon Tank whole, its head clear of the tower's wall, also from a snapshot, the Epoch's shaft and sea (check `wide-scenes-stand-whole`) |
| `tools/wide_side_colours_cmp.py` | an object a script recolours keeps its colours past the game's own picture (check `wide-side-colours`) |
| `tools/wide_side_light_cmp.py` | a figure past the game's own picture takes the scene's light, and stands before or behind another, as in it (check `wide-side-light`) |
| `tools/display_pic_cmp.py` | "The display's" picture size for a screen (check `display-picture-size-follows-the-screen`) |
| `tools/display_tall_cmp.py` | the field's extra lines in "The display's" picture (checks `display-extra-lines-show-the-room`, `display-extra-lines-take-the-windows-of-the-picture`, `display-extra-lines-figures-meet-the-windows`, `display-extra-lines-world-map-in-a-tall-window`) |
| `CT_WIDESHOTS`, `CT_MOTCHECK`, `CT_MOTDUMP`, `CT_NATIVECHECK` | probes ([DEBUG_SURFACE.md](DEBUG_SURFACE.md)) |
