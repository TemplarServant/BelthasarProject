# Decoupling the engine from the SNES

> **Where it stands (2026-12-31): what 1.0 asked of it is in.** Rooms, fights, the world map, the special scenes, the title
> and the menus each decide their frame first and then draw it. What draws reads the frame's parts (`src/core/frame.h`) or, in a
> fight, a copy of the module's page and host taken for that picture (`src/app/field_fight.h`), and changes no game state.
> Three guards keep it so:
> - `drawing-changes-no-game-memory-over-the-attract` (CT_DRAWPURE): the 128 KB before and after each picture's drawing are the
>   same bytes, in rooms, fights and stages;
> - `layer-check-ratchet`: a file that only draws may not name the running game's state (`DRAWERS`), and every include that
>   crosses the layers has a written reason (`ACCEPTED`) or fails;
> - `tools/port_ab.py`: the pictures of two builds are the same bytes.
>
> **What stays, on purpose:**
> - a fight's copy has the module's own layout. Its painter makes the list of what is on the screen from the copy; it is not yet
>   given a list made by the game's side;
> - the lines of a fight, the overworld's mode 7 and a `$C3` stage's HDMA stay raster records (registers a line). A stage fills
>   its own picture's image in its NMI;
> - `g_fieldVram` and `g_fieldCgram` are the PPU's image, not the game's state: the drawing reads them;
> - the menus' few drawing helpers with file state (`mHalfBand`, `mChromeZero`, the sprite clip): set and used within one draw.
>
> Since 2027-01-02 the code goes on to the owner's final goal ("The goal" below), in five more parts, all of them in 1.1 ("The five
> parts", under "Version 1.1"). The history of each phase follows.

> **Status (2026-12-15): approved by the owner, P0 in progress.** P0's ratchet is in: `tools/layer_check.py`
> (check `layer-check-ratchet`). Baseline: 186 files in layers, 132 rule crossings, 12,960 raw WRAM offsets.
>
> **P1 began with the battle (2026-12-17)**, ahead of F11's last 16 mover ops (they waited on P2's slice of the field
> objects and moved with it, 2026-12-22; the battle does not touch the field VM). The battle's 1,485 offsets were
> derived from the notes and the ROM; 696 got a `BR_*` name in `src/core/battle/battle_ram.h` (the others are bytes of a named
> word, record or array) and 4,755 indexes in `src/battle*.c` now read by name (raw offsets 12,851 -> 8,102; 442 are
> left in the battle). A byte with two meanings, a scratch, a `$7F` byte or one without a derived meaning keeps its
> number; so do the combatant-indexed views of the enemy-slot arrays (base - 3), which wait for a rewrite of their
> sites. The menus followed (2026-12-17): 125 `MR_*` names in the new `src/core/menu/menu_ram.h`, 929 indexes in `src/menu*.c`
> and `src/field_menu*.c` (a byte the battle names too is read by its `BR_*` name; raw offsets 8,102 -> 7,182).
> The overworld next: 86 `WR_*` names in `src/core/world/world_ram.h`, 661 indexes in `src/world*.c` and
> `src/app/field_worldloop.c` (raw offsets 7,182 -> 6,524).
> Then the harness's battle and overworld sweeps and `src/app/host_world.c` took the names their engines have (14 new
> `WR_*` PPU shadows; 6,524 -> 6,406), and the field engine outside its VM (2026-12-18): 131 `FR_*` names in the new
> `src/core/room/field_ram.h`, 1,244 indexes in 38 files (`src/field*.c`, `player.c`, `collision.c`, `boot.c`, `audio.c` and
> others; raw offsets 6,406 -> 5,178). The per-object rows (`$0A00-$1C81,X`) keep their numbers there unless
> `field_vm.h` names the byte: they are named with P2's slice of the field objects. `lz.c` (the data layer) keeps its
> numbers.
> The window wipe and four stages (2026-12-26): `src/core/room/wipe.c` 24 -> 8, `src/core/stages/seq_entry3.c` 23 -> 1, `src/core/stages/seq_entry4.c` and
> `src/core/stages/seq_entry13.c` to 0, `src/core/stages/seq_entry4pic.c` and `src/core/stages/seq_entry7pic.c` 16 -> 1; seventeen names new. The eleven left are
> scratch: `$00F0-$00F4`, and the caller's bytes the seed C3/02DD folds in, whatever they hold.
> The sequence stages (2026-12-18): 63 `SR_*` names in the new `src/core/stages/seq_ram.h`, 400 indexes in `src/seq_*.c` (raw
> offsets 5,178 -> 4,784). The per-stage work bytes that mean another thing in another stage and the `D = $0300`
> parameter block the C3 routines share keep their numbers.
> The field VM (2026-12-18): `tools/name_tables/field_vm.json` (502 rows, every one an existing name or a name now in
> `src/core/room/field_vm.h`) over `src/core/room/move.c`, `src/ct_vm*.c`, `collision.c`, `player.c` and `oam.c`, 2,306 indexes (raw
> offsets 4,645 -> 2,407). Nine new `FV_*` names are bytes another engine names differently (`$0A00`, `$0D00`,
> `$0F00-$0F01`, `$1580`, `$1D24`, `$1D37`, `$C800`, ...), checked against the disassembly; two medium rows stay in
> `field_vm_held.json`. `move.c`'s `$7F` base `0x10000 + ...`, the script heap `sc->raw[...]` and `ctLoaderTbl`'s
> direct-page base keep their numbers.
> The battle's leftovers (2026-12-22): 27 more `BR_*` names, each from the ROM's own accesses to the byte, and the first
> names of the `$7F` plane (`src/core/bank7f_ram.h`, `B7_*`: the fight's outcome, the killed slots, the magic flags, the text
> arguments), 110 indexes in nine files. A byte the ROM only clears and never reads keeps its number (`$AE4F`, `$AE51`,
> `$A869`, `$95D2`, ...), and so does the direct-page scratch `$80-$8D`. `battle_effects.c` and `battle_draw.c` follow
> when the pull requests open on them are in.
> The fight's commands and its victory (2026-12-26): `src/core/battle/battle_victory.c` 21 -> 1, `src/core/battle/battle_command.c` 21 -> 5, all with
> names the header had. The six left wait for a name of their own: `$960E`, `$A869`, `$AE4C`, and `$B1F4`, a seat there.
> The field's fight hand-over, its load and the overworld (2026-12-22): 21 more names (`WR_*` the circle builder C3/0008's
> parameters, the Black Omen's place, the scanner's finds and the three cell tables; `B7_*` the field HDMA channels'
> records and the held song) and the existing `FV_*` / `MR_*` ones over the enemies' staging, 190 indexes in twelve files.
> `B7_IMAGE(o)` is a bank `$7F` byte's place in the flat 128 KB image. The story bytes the code reads have their names since 2027-01-02
> (`B7_LAVOS_DAY`, `B7_EPOCH_ARRIVAL`, ...; of `B7_STORY_019A` one bit's meaning is not known). A VRAM word address keeps its number
> (`g_fieldVram[0x7100]`).
> Six files of the room again (2026-12-26): `src/app/field_sprite.c`, `src/app/field_state.c`, `src/app/field_battle.c`, `src/render/oam.c` and
> `src/core/room/objslot.c` to 0, `src/app/field_scene.c` 19 -> 4; nine names new. The four left are no WRAM: a font's bytes, and VRAM words.
> The stages (2026-12-22): 23 more names (`SR_*` entry 5's mosaic, the VRAM DMA helpers' parameters, the stars, the race's
> result; `B7_GW_*` the gate warp's HDMA tables and the story page it puts aside), 95 indexes in eight files. The page
> `$00F0-$00FB` is a scratch of every routine: only the DMA helpers' uses of it carry the names.
> Three of their files again (2026-12-26): `src/core/stages/seq_entry5.c` (39 -> 11), `src/core/stages/seq_stage.c` (38 -> 4), `src/core/stages/seq_gwarp.c`
> (31 -> 0), fourteen names new. The gate warp's direct page `$0500` has its cells by name in the file (`GW_*`). The fifteen
> left are that scratch page, `$00F0-$00FA`, which the seed C3/02DD folds in.
> The VM's window effects (2026-12-25): `src/core/room/ct_vm_window.c` reads by name (raw offsets 169 -> 6), one name new
> (`FR_IRIS_RADIUS`). The `ct_vm*.c` files read a named byte with `ram8` / `ram16` and write it with
> `setRam8` / `setRam16`; `WRAM_AT(name)` is its 24-bit address, where one is kept or added to. The six left are the
> `D = $0300` base the circle's and the quad's routines share.
> `src/core/room/ct_vm_frame.c` the same day (94 -> 1): three new names (`FR_TEXT_PAUSE_COUNT`, `FR_BG2_WAVE_ON`,
> `FR_CIRCLE_WARP_FRAMES`); `$0133` keeps its number, a byte C0/1FF0 clears and no reader found.
> `src/core/room/ct_vm_objload.c` (38 -> 1): two new names, the links of an OBJ palette slot's sharers (`FV_OBJ_PAL_PREV`,
> `FV_OBJ_PAL_NEXT`); `$01D9` keeps its number, a direct-page scratch.
> `src/core/room/ct_vm_wram.c` (28 -> 4): two new names (`FR_MENU_REFUSED`, `B7_OPENED_DOORS`). The four left are the port's own
> seeds at `$1BA7` / `$1BA8` / `$1BAA`, and `$012F`, which the load clears and whose meaning is not derived; `$0178`,
> cleared next to it, is `FV_JOINER_ANIMATES_FIRST`, the name `src/core/room/move.c`'s step derived.
> **The count tells the truth (2026-12-25).** Until here `tools/layer_check.py` saw a raw offset only as
> `[0x1D2A + ..]` or as `r8(m, 0x7E....)` with a bare name for the first argument. `r8(sc->mem, 0x7E1800)`,
> `rd16(s, 0xAAFC)`, `[(0x5E4B + b) & 0xFFFF]` and `memcpy(v, s + 0xB400, n)` went uncounted, and an array's declared size
> counted. It now reads four forms (index, bank, accessor, pointer; its text says each one and what stays out), so on
> the same sources the number goes from 1,035 to 3,806, and the earlier totals above are of the old count. With the new
> one the first baseline (2026-12-15) would have been 15,957. Both leave out `field_tests.c`, a test like the harness's.
> `src/core/room/move.c` (2026-12-26, 114 -> 9): twelve names more. Ten are the edges of the field's tilemaps (`FR_EDGE_*`: what is
> built, its VRAM words, its bytes) and the metatiles' records (`FR_BG12_METATILES`, `FR_BG3_METATILES`); the map's builders
> say the bytes of their direct page `$1D00` by name too (`DPG(name)`), which the count does not see. The nine left are bytes
> the ROM only zeroes there: `$01E4`, `$0132`, and the pairs `$0183`, `$0187` and `$018B`.
> **The state by name (2027-01-02).** The count above does not see a byte named by its neighbour (`BR_HP_CUR + 1`), nor the
> low page and a record's fields by number (`sheet[0x29]`). `layer_check.py` counts both now, a file at a time, down only:
> 4,140 and 2,758 that day, 4,113 and 2,712 once the names below were in.
> A neighbour in the second bank (`B7_IMAGE(B7_X) + 1`) has a count of its own since the wave's review, 54. What takes them away is a view (`src/core/state/`): a struct over the bytes, reached through one function,
> so that the storage behind it can move. The character's sheet is the first, used by the equipment and the tech screens.
> `tools/views_same.py <base>` proves such a step: the same bytes, function by function, from the sources.
> **The names again (2027-01-02, V2, V3, A1, A2).** Raw offsets 822 -> 77. The room, the host, the menus, the data, the sound, the worlds
> and the stages have none. The 77 are the fight's. In its rules, 63: the motion record of an effect's slot, which means three things by the
> effect and waits for a view; bytes the game only clears; `$AE51`, read, its meaning not derived; and three hardware registers' numbers that
> land in the RAM. In what draws it, 14, in the files the list of figures replaces or changes.
> How a naming step is made and proved:
> `tools/name_offsets.py` applies a table of derived names (only to the `$7E` image's pointers), and
> `tools/obj_identity.py <base>` compiles every source before and after and requires byte-identical objects, so a
> naming step needs no run of the suite beyond the checks that read the sources as text.
> `tools/moved_same.py <base>` does it function by function, wherever each stands now: a move between files is proved by it, and
> what it lists as different is what was edited.
>
> The owner's answers
> ([DECISIONS.md](DECISIONS.md), 2026-12-15):
> - before 1.0;
> - to P6;
> - the UI lifted to widgets;
> - the frame's module order as proposed.
>
> Each phase still goes PR by PR. Since 2026-12-22 the order of the work is the agent's to decide, and the owner is asked
> again when this plan is complete ([DECISIONS.md](DECISIONS.md)).

## The goal

The project's purpose is the faithful game, modernised: a base that mods, and later remakes (HD, HD-2D), can build on.
Today the engine is faithful, but it is faithful *in the SNES's shape*:
- its state is the cartridge's 128 KB of work RAM;
- its pictures are PPU re-implementations;
- each mod is written again inside each compositor.

The goal is to keep the faithfulness and change the shape. The game's logic should talk about the game (a party
member, an object's position, a fade), and the SNES's shape should survive only where it is the truth we check
against.

**The final goal, in the owner's words (2027-01-02, translated from Portuguese):** "a Chrono Trigger that behaves the same way as on the
SNES, but without its couplings and technical limitations. The code must be organised, human-readable and simple." Every line is judged by
it, so the 128 KB is where the state lies today, not where it has to stay: see P5.

**What this is not:**
- not a behaviour change: every phase ends with the vanilla game byte-identical on the oracle, as today;
- not a way around the mandate: the ROM and the oracle stay the only truth for the vanilla game;
- not a rewrite in one piece: each phase is a series of PRs, each one green.

## Where the coupling is today (measured 2026-12-15)

### 1. State is kept in three styles

| Style | Where | Example |
|---|---|---|
| **Two copies of one truth** | the live field VM, `struct CtScene` (`src/core/room/ct_vm_priv.h`) | `st[]`, an object's place in its script, its level and its saved places, next to `$1180,X`, `$1C00,X` and `$7F0580`; `raw` / `body`, the script, next to `$7F:2000`; about 20 members of `CtVmActor` and `CtScene` that repeat a byte (`facing`, `dead`, `px16`, `bright`, `playerObj`, the text box). `tools/vm_shared_census.py` counts the uses of the first two and the places that write an object's IP, and none may rise. (Gone by 2026-12-25: the positions `fx/fy`, `mode`, `mspd`, `coll/collMap`, `c1C81`, `cycles`, `b00` and the step's velocity.) |
| **Named offsets into the image** | the battle (`src/core/battle/battle_ram.h`, `BR_*`) | `BR_READY_QUEUE = 0xA6D9`. About 1,400 named uses, but still about 340 raw `mem[0x....]` in `src/battle*.c`. |
| **Raw offsets** | everywhere else | About 16,000 hex indexes in brackets in `src/*.c`, most of them WRAM, in 99 files. The most: `move.c` 1,123, `battle.c` 757, `battle_effects.c` 698, `world.c` 551. |

The measurements are counts of the text and include some VRAM and table indexes. The commands are under
[Measurements](#measurements).

### 2. Every module draws through a PPU of its own

Each one composes from VRAM/CGRAM images and per-line records (HDMA, windows, colour math). There are about 15 of them:
- the field (`scene.c` + `field.c`);
- the battle (`battle_draw.c`, `battle_effects.c`);
- the overworld (`host_world.c`, then `world_pic.c`);
- the eight `$C3` stage pictures (`seq_*pic.c`) and the gate warp;
- the title (`title_intro.c`, then `title_pic.c`);
- the menus and the text (`menu.c`, `host_text.c`, `menu_tilebuf.c`).

Because of that, every mod is written again inside each of them:
- the widescreen in `field_wide.c` / `field_tall.c`, `CtBattleFxLayerComposeWide` and `title_intro_mods.c`;
- the frames between in `fieldnative.c`, `seq_pic.c`'s `CtSeqPicBetween` and `title_intro_mods.c`.

X5's survey of 60 combo techs and 108 enemy actions is the price of that, paid once per compositor.

### 3. The checks are tied to the WRAM bytes

This is the coupling that **must survive**, because it is how the mandate is checked:
- `--vmdiff` compares the image byte by byte;
- `--shadow` runs a C routine *on the oracle's own WRAM* (`CtShadowEntry.run(…, uint8_t* wram, …)`);
- the 54 `--sweep*` modes micro-execute routines on WRAM images;
- the playthrough grades legs on locations, story, party and gold read from WRAM;
- the picture checks grade framebuffers against the oracle's PPU.

Any decoupling that breaks these breaks the mandate. Every phase below keeps them working, unchanged or through an
adapter.

## Is a layered structure the right shape?

**Yes, for the direction of the dependencies, though not as a strict stack.** The shape that fits is *ports and
adapters*:
- the game's core (its state and logic) in the middle;
- everything SNES-shaped, and everything platform-shaped, at the edge as an adapter that depends on the core;
- the core depending on nothing at the edge.

A strict stack, where each layer talks only to the one below it, does not fit, because the edge has two kinds of
consumer that are not above one another:
- the *renderers* consume the core's frame;
- the *verifiers* (the oracle harness) read and write the core's state in the cartridge's format.

Both depend on the core, and neither on the other.

**Rejected alternatives:**
- **ECS or a generic engine.** The ROM has a fixed object table (64 slots), a fixed party (3 of 7) and one event
  machine. An array of structs models that exactly. Generalising beyond what the game does is invention in
  architecture.
- **A rewrite in one piece.** The suite (~630 checks, the 160-leg route) is the only thing that proves faithfulness,
  and it can only follow a change that comes in small steps.
- **Dropping the WRAM comparison for a typed-state comparison.** The oracle only *has* WRAM. The comparison stays in
  the cartridge's format, through a codec (below).
- **Leaving it as it is.** Then every mod stays one implementation per compositor, and a remake would have to unpick
  15 PPUs.

## The target

```
            +--------------------------- edge: adapters ----------------------------+
            |  Platform        Render backends            Audio backends    Verify  |
            |  (SDL, input,    - reference (SNES raster,  - SPC driver in C (bus,   |
            |   files,           pixel-exact)               (sound/)        codec,  |
            |   presenter)     - HD / HD-2D (mods)        - others (mods)   oracle) |
            +--------^-----------------^-------------------------^-------------^-----+
                     |                 |  Frame (per tick)       | SoundCmd     | WRAM bytes
            +--------+-----------------+-------------------------+-------------+-----+
            |  Core: game logic -- event VM, movers, collision, camera, battle,      |
            |        menus, the $C3 stages -- one 60 Hz tick, deterministic          |
            |  State: typed model (party, inventory, flags, objects, camera, ...)    |
            |  Data:  ct_assets.dat and the table pack, typed                        |
            +------------------------------------------------------------------------+
```

**Dependency rules.** A check (`tools/layer_check.py`, a ratchet like `vm-shared-census-ratchet`; check
`layer-check-ratchet`) enforces them on the include graph. A file's layer is its folder; the few exceptions are named in the tool.
1. Core and State include nothing from the edge. They include no SDL, no `present.h`, no `snes/*.h`, no
   `field_canvas.h`.
2. A render backend reads a `Frame`. It reads neither WRAM nor `CtScene`.
3. Only the Verify adapters (bus, codec, harness) know WRAM addresses. The ROM's own scripts reach state through the
   bus (below), never the core's code.
4. A mod is an adapter, or an opt-in hook the core offers. With its option off, the vanilla path runs no mod code.

## Three seams, each cut where the ROM itself changes language

The no-invention rule applies to the architecture too. Each seam is placed at a boundary the ROM already has: the point
where the cartridge stops computing *the game* and starts computing *the hardware*. The interface then carries exactly
what the ROM hands across that boundary, nothing guessed.

### Seam 1 -- state: the bus and the codec

- **The address map** (`src/state_map.h`, generated from a table checked into `tools/`) gives each WRAM byte the port
  uses one entry: an address range, the typed field it is, the routine and note that derive it, and its class.
  - **State** lives across frames and is graded.
  - **Scratch** is a routine's temporary.
  - **Unused** is a byte the ROM never touches.
- **The bus** serves the ROM's own data, which speaks in addresses. The event scripts poke WRAM by address: op 4B wrote
  `$7E:1D2A = 0000` in the Sunken Desert. So do the battle scripts and the `$C3` stage scripts. The bus maps
  `address -> field` for those reads and writes, and only those ops use it. That one table is the only place an
  address meets a name.
- **The codec** is the same table run in bulk:
  - `encode(state) -> 128 KB` for `--vmdiff`, the shadow, the sweeps and the state files;
  - `decode(128 KB) -> state` to seed from an oracle state or a recipe.
  - The cartridge's save format (`ct_sram.srm`, 8 KB with its checksum) stays the save format, through the same codec.
- **Aliasing**, the hard part, is handled explicitly:
  - The ROM reuses bytes: the direct page `$00-$FF` across routines, overlapping structures per mode (the battle's
    `$7E:9xxx` is other things on the field).
  - The model allows a *union per mode* where the ROM switches the meaning at a known point: the battle's boot, a
    location load (C0/58CA's clears).
  - Scratch is **not** modelled: the C routine keeps it in locals.
  - Leaving scratch out is safe only with a proof that the leftover value is dead, i.e. written before read on every
    path. That proof comes from the oracle: a read/write tracer (a new harness mode, oracle side only) over every
    recipe state and every route leg, showing no read of a scratch byte before a write in the same frame. A byte
    without the proof stays State.
  - `encode` then writes the oracle's scratch where a check compares the whole image, the shadow's existing
    `CtShadowSkip` lists, extended from a table.

### Seam 2 -- the picture: a frame, cut upstream of the hardware lowering

The core publishes one `Frame` per tick. A backend draws it. The frame is cut where the ROM still holds game terms:

| What | Cut at | So the frame holds |
|---|---|---|
| Sprites | before the OAM assembly `C0/B276` (`oam.c`) | each object's world position, sheet, frame, palette, priority and draw order (the ROM's 4-line band list) |
| The map | before the tilemap uploads and the ring (`CtFieldSceneSetRing`, `field_tilecopy.c`) | the layers' metatile grids, their scroll, the z-planes, the tile animations' state |
| Windows and effects | at the effect routines' inputs: the iris `C0/21E1`'s entry and circle, the wipe `C3/01E4`, the HDMA builder `FD/C2C1`'s request | "an iris at (x, y), radius r", "a wipe at phase p", not the per-line tables |
| Colour | the palette (`$7E:2200` page) and the colour math as the ROM requests it (`$0BE0`, `$0BD7/8`) | palettes and blend intents |
| Raster-only programs | the battle's per-line scroll records (bank CD), mode 7's matrix | an opaque *raster program* for the reference backend, with a declared fallback for the others |
| Text, menus, HUD | the ROM's own UI machines, before they write tiles: the window programs and list screens of bank C2, the textbox machine `C0/1F87`, the battle HUD `CD/05B2` | widgets: a window, its list, its cursor, its text and its state, with the structure the ROM gives them. The reference backend lowers them to the same tiles (owner, 2026-12-15) |

- **The reference backend** lowers the frame the way the ROM does, using the ports that exist today (OAM assembly,
  HDMA builder, layer bake), and must be **pixel-identical** to today's compositors on every picture check. That is the
  gate.
- **One reference backend** replaces the ~15 compositors over time. The mods move onto the frame once:
  - widescreen = draw the frame wider;
  - resolution = draw it bigger;
  - frames between = interpolate two frames, which become generic instead of a write per compositor;
  - an HD-2D backend = draw it in 3D from the same frame.
- **The field's frame, part by part** (`src/core/frame.h`; each part replaces the reads a pass made of the engine's state,
  and the gate is the same pictures):

  | Part | State | What is left |
  |---|---|---|
  | Sprites (`CtFrameObjs`) | in: the field's pass and the overworld's OBJ lines (`world_pic.c` worldObjLine) read it and nothing else; the overworld's part is `CtFrameWorldObjs` since 2026-12-21, filled once a frame by `owFrameObjsFill` with each entry's figure (`CtFrameWorldFigs`: the draw list's nodes, named by class and descriptor) and the uncut pieces the widescreen draws (the time gauge and the world map decode their own, with their own OBSEL); the fight's OAM-sourced pieces draw from the fight's own (2026-12-20, "The battle's sprites" step 4) | the cut above the OAM placement (the object list): a recording beside the placement, the drawers staying on the OAM, in four steps, **all in** (2026-12-23, disasm/notes/object_list_above_oam.md): the field's list (`src/core/room/draw_list.c`), the ids read from it (the tag table is gone), the fight's list (`src/core/battle/fight_list.c`), and what the ROM draws asked of it by the widescreen's sides (`CtFieldDrawn`). Left: the drawers still take their pixels from the OAM's entries, so art larger than a frame's 16x16 units has the list to name it and no drawer of its own; the lead's animation tick left the drawing 2026-12-21 (`fieldLeadAnimFrame`, called in `field_fill.c` before the first pixel); the sheet drawer (`CT_OAMRENDER=0`), a second compositor, was retired 2026-12-22: `fieldOamDraw` is the field's only sprite drawer, `drawSprite` stays for the mods' objects outside the view; the objects the mods draw past the view are gathered, then drawn, since 2026-12-22 (`CtFrameSheetObjs`: `fieldWideLatchFrame` / `fieldWideObjsDraw`, `fieldTallObjsFill` / `fieldTallSprites`), still from the sheets; the overworld lead's pose bookkeeping left the compose the same day (`owLeadPoseFrame`) |
  | Windows (`CtFrameWindows`) | in, passed to the passes that only read it (`const CtFrameWindows* fw`): the window tests (`bgWinIn` / `bgWinAt` / `bgWinPart`, `fieldColPassOn`), the colour window's math `fieldColWindowApply`, the sprite plot (`spritePixels`, `drawSprite`, `fieldOamDraw`), `fieldWideObjsDraw`, `fieldBgWindowFrame`, `fieldBattleCompose`, `fieldWideAssemble`, `fieldSelftestEnd`; main() and the overworld's frame hand them `&g_frame.windows` | the builders write the global (`field*WindowRows`, main()'s `objOffRow` and held rows; `fieldWipeFill` and the overworld's `owWipeRowsFill` take the part); the passes that both build and read still name it (main()'s field compose, `fieldBg3WindowFrame`, the overworld's frame, which fills the wipe rows and hands the part on). The extra lines' bands (`fieldTallRows` / `fieldTallSprites`) read it since 2026-12-21 and change only a copy of their own. What each window is stands beside its rows: the circle, the quad and the curtain, below |
  | The sprites' screens per line | in (`CtFrameWindows.objOffRow`) | the sprites' colour-math state (`g_objSub*`), which is built from the map's bake |
  | The map (`CtFrameMap`) | a pixel of it from its layers alone (`map_layers.c` `CtMapPixelAt`), since 2026-12-22, in the shadow: equal to the canvas in nine planes with BG3's line rows, the tilemap's cells, BG2's lines, the still backdrop and the glow row (check `field-map-from-its-layers-equals-the-canvas`; every location's first second). **The map itself since 2026-12-23**: its layers are three grids of 8x8 cells (`CtMapLayers.grid`: the tile, the palette, the flips, the priority), and the picture is composed from them in 32x32 blocks, only where the frame reads it (`CtMapCanvas`; `fieldMapNeed` in `field_frames.c` says where). A bake is a commit of the scene (`CtMapCanvasBake`), with no pixel in it; `CtFieldSceneBake`, the whole map composed layer over layer, is the check's reference only. The pixels inside window 1 (`CtFrameWindows.map`, `mapOff`), the arena rows whose layers move apart and the fight's layer alone (`CtMapLayersAlone`) are drawn from it: the whole-map second composes (`CtFieldSceneBakeLayersOff*`, `...LayerAlone`) are gone. Past the room's edge (mods), since 2026-12-22: `CtFrameMap.edge` (`CtFrameEdge`: the scroll mask, the wrap, the backgrounds that go on past each side, the Steam margins) is decided once a frame and read by the sides, the extra lines, a fight's sides and the frames between. The part still hands out a raster (it counts in the raster share): borrowed pointers to the canvas and its side planes (`CtMapCanvas` -- coverage, motion coverage, the two OBJ level maps, the main screen before the math, the sub screen ), the bake's generation (`CtFieldSceneBakeGen`, bumped at every `CtFieldSceneCommit`), the colour math as the picture takes it (one value per picture) and the crop (camera, widescreen / fill offsets, the fight's per-line records `arenaD` / `arenaRow`). `fieldFrameMapFill` fills it once a frame in main()'s compose, after the last bake and the line records; passed as `const CtFrameMap*` to the readers it replaced: the base copy, the map's motion owners and `mot->canvas`, the `g_objSub*` mask, the stencil sources (the OAM pass's), both foreground passes, the colour window's coverage; and (2026-12-20) the window re-compositions' crop (`fieldBgWindowFrame`, `fieldBg3WindowFrame`, main()'s BG3-window backdrop: the map without the masked layers is cut where the map is, `ctFrameMapWrap`), `fieldArenaApartFrame` (the main screen before the math, the coverage, TM, CGADSUB, the rows' records `lineD` / `lineRow`), `fieldColWindowApply` (the coverage, the bake's sub screen, its layer bits, the main screen before the math and its math -- its own `CtFieldSceneScreens` call is gone; the caller still gives the crop, a tall band's being its own), the taller picture (`fieldTallRows` / `fieldTallSprites`: the canvas, the priority tiles, the coverage, the level map), `fieldWideSides`' crop (the camera, the wide width and the view's column), and the fight compose (`fieldBattleCompose`: the canvas, the priority tiles, the coverage, the level maps, the OBJ-on-sub setup, TM / TS). `fieldHiddenBg`'s cache is keyed on the generation, not the canvas's address; and (2026-12-21) the six layers apart (`layers`, `CtSceneLayers`), filled only when a mod's picture takes them and read from the part by `fieldWideSides`, `fieldTallRows`, the fight's sides and the frames between | the six-layer form (the plan's metatile grids, scroll, z-planes; `CtSceneLayers` with `CtMapLayers` around it is proven equal to the map's canvas; not yet covered: a sprite mixed as a sub pixel, `colFixMap`, the apart rows), not storage-only. Left, and why: `fieldHiddenBg` runs before the frame's bake (main()'s scroll pass) and reads the six layers (`CtFieldSceneLayers`), keyed on the generation already; what is drawn past the room's edge and the native frames between read the six layers, not the raster, at the offsets of `CtMotFrame` (a fight zeroes those, so they are not the map part's); `CtMotRaster` reads `CtMotFrame.canvas`, which the compose sets from the map (`mot->canvas = map->rgb`) and which the stages fill too -- a generic part of its own; `fieldBattleCompose`'s crop stays `fm->view.camX` / `arenaD` (the 256 view's camera after `fieldWideSides` undid the wide shift, raised by `bRaise`), and the room's scroll mask (`Field.mx0` ...) is the location's, not the map's; `CtRenderScene` / `CtRenderFieldBase` are producers (the viewer's and the harness's renderer, the no-scene fallback bake in `fieldLoad`), not readers of a frame |
  | The circle (`CtFrameWindows.circle`) | in, as an intent beside the rows (2026-12-24): the centre, the radius and the form C3/0077 is asked for, and the text box's band over it (disasm/notes/field_iris_window.md sec. 12); the rows made from it alone are the picture's, line for line, for every entry of C0/21E1 that builds a circle and in the 512 locations | the picture is drawn from the rows; the warp circle's (entry 0C) outside is lines only |
  | The quad (`CtFrameWindows.quad`) | in, as an intent beside the rows (2026-12-24): the four corners C3/0EFA is asked for (disasm/notes/field_quad_window.md, "The window as an intent"); the same rows from them alone, for every FE op of the scripts and in the 512 locations. How channel 5 hands out a circle's or a quad's lines, the text box's band over them: `CtFrameWindows.win1` | the picture is drawn from the rows |
| The wipe's rows | in (`CtFrameWindows.wipe*`, the field's and the overworld's); and as an intent beside them (`CtFrameWindows.curtain`, 2026-12-24): the direction, the step and each step's seed -- a phase alone does not say the ragged edge -- from which the same lines come (disasm/notes/field_window_wipe.md, "The curtain as an intent") | the picture is drawn from the rows |
  | Brightness (`CtFrameScreen`) | in, as the level AS DRAWN (storage-only): `level` (the field's min(`$0119`, the transition fade) with the menu's fade frames over it, or the overworld's min(`$1C|$1D`, the fade)), `levelOver` / `over` (the second stage the port draws after the field picture: the defeat wait's level after the fight's last sprites, a fight's `$2100`), `blankFrom` (the V-IRQ's line 211, 224 when none) and `motLevel` (what the mods dim with). `g_frame.screen` is filled at the lines that compute each value today (main()'s compose: the field level, the defeat, the fight's `battleInidisp`, the IRQ blank; the overworld's frame; `fieldMenuPhaseFrame`'s fade frames; and (2026-12-20) the menu shell's frames, `fieldMenuShellFrame` (`$0D10` as the picture takes it), and the close's fade over the frozen picture, `fieldMenuCloseFrame`) and replaces `FieldMain.defeatBr` / `motBright` / `fieldBlank` / `menuBriPic`; read by the field's three applies, the fight compose's mosaic line, `fieldWideAssemble` (`const CtFrameScreen*`, the field's and the overworld's), the wide fight's sides, `CtMotSettle`, `fieldTallBright`. The game state that decides the level (`$0119`, `fadeBri`, the menu / defeat / resume flow) is untouched and not read through it | the ROM's order: the level shipped at the NMI (`$0119 ?: $80`) instead of at the compose, after `fadeBri` stops being a game gate on the field (the location change's commits read it) and the host ramps that stand in for C2's entry and naming fades are derived; `fieldResumeEnd` (C0/2842-2844) out of the compose; the menu's fade frames and the overworld's to fill the part and hold the last picture instead of scaling `menuFb` (the game reading its own last picture) themselves; the overworld's render-path WRAM writes (`WR_BRIGHTNESS` / `WR_FORCE_BLANK`) into the fade objects' tick; the stages already ship INIDISP in their picture image |
  | Palette (`CtFramePalette`) | in: CGRAM as the field's NMI shipped it (C0/712E), BGR555 words, filled wherever `g_fieldCgram` is written (the NMI's upload, a seed's page in `fieldMapFromWram`), so it is that image word for word. Read through `const CtFramePalette*` by the caption plane (`fieldBg3PlaneRow`, `fieldCaptionPlaneImage`), the text box (`CtFrameTextBox.pal` points at the part: the glyph tones, the hand; the window's PPU draw), the backdrop's readers (`fieldColWindowApply`, `fieldWipeFill`; `fieldBackdropRgb` reads the part) | readers of `g_fieldCgram` that are the NMI's or the sprites' side: the bake's CGRAM (`CtFieldSceneSetCgram` in `field_nmi.c`), the OBJ rows (`field_sprite.c`'s `cgramOv` fallback, `field_tall.c`'s object rows: the OBJ half is `CtFrameObjs.pal`), the fight's `fxCgram` copies (field.c's entry frames, `field_flow.c`), the dump (`field_scene.c`); the text box's per-line colour math (`g_tb*`) is the text box's part |
  | The text box (`CtFrameTextBox`), the caption plane (`CtFrameCaption`) | in. **The box as an intent** (2026-12-21): its place and open band (`on`, `top`, `band` = the ramp `$0127`), the window's four lines as VRAM holds them (`str`, `linePos` / `lineN`), the decision's hand (`handLine`) and its colours (`pal`), filled from the box machine's state once a drawn frame (`fieldTextBoxFill`, `field_frames.c`) and drawn by one function for a dialogue and a decision (`drawTextBox`, `host_text.c`), which reads nothing else of the box; the draw's mode globals (`tbAnimBand`, `tbCream`, `g_tbTextCgram`) are gone. The raster's records of it (2026-12-19, storage-only): the box's per-line rows as the window's HDMA hands them out -- channel 4's BG3 lines and the box's own records (`bg3Row`, `boxRow`, `bg3On`), channel 6's CGADSUB / COLDATA with channel 4's TS (`math`, `fix`, `ts`, `mathOn`), CGWSEL / WOBJSEL as the NMI pushes them, channel 5's window 1 edges (`winL` / `winR` / `winOn`) -- were the `g_tb*` globals; filled by `fieldHdmaTmRows` / `fieldHdmaMathRows` (`field_window.c`), read through `const CtFrameTextBox*` by the box's draw (`host_text.c`: `drawCtWindowPpu`, `tbBoxInTable` / `tbBg3Clip` under `drawTbSlots` and the decision box's hand). The caption plane's flag, scroll and BG3SC (`on`, `hofs` / `vofs`, `bg3sc`: were FieldMain's `bg3Plane` / `bg3H` / `bg3V` and a WRAM read of `$7F:14F2` in each reader), filled once a frame by `fieldBg3PlaneFill`, read through `const CtFrameCaption*` by `fieldBg3PlaneRow` (both priorities) and `fieldCaptionPlaneImage` | the window's picture (`g_winIdx`, `tbWinPx`), built per location, not per frame; the CT_TBTRACE census (`g_tbBoxes` ...), a trace. The caption's latch `g_bg3Plane` (the VRAM sink's) is engine state; the plane still reads the VRAM image (`g_fieldVram`) for its map and tiles |
  | The overworld's picture (`world_pic.c`; filled by `host_world.c`) | sprites, wipe rows and level in (the rows above); the palette in (2026-12-20, storage-only): `g_frame.worldPalette`, a `CtFramePalette` (BGR555 words and, new in the struct, the same words as RGB888 `rgb`, which the field's fill now fills too) filled wherever the world's CGRAM image `World.cgw` is written (`worldPalRefresh`: the NMI's upload C2/01A6, the loader's DMA, a capture's seed), replacing `World.pal`. Read through `const CtFramePalette*` by every colour the picture takes: `worldComposeAt` (the map's layers, the clouds' math, the OBJ layer, both colour-math operands), `owComposeSub`, `owWindow1Pass` (and the wipe's backdrop `wipeBd`), the mode-7 pictures `worldComposeGauge` / `worldComposeMap`, the native frames between `owRasterNative` (through `OwNat.world`); `owFrameObjsFill` fills the sprite part's OBJ rows (`CtFrameObjs.pal`) from it. The registers and the line words in (2026-12-21, storage-only): `CtFrameLines` (`g_frame.world.lines`) holds what the NMI pushed (TM / TS / TMW, W12SEL / W34SEL / WOBJSEL / WOBJLOG, CGWSEL / CGADSUB, COLDATA, the mosaic, WH2 / WH3, mode 7's shadows; HDMAEN / WH0 / WH1) and, per table line, each HDMA channel's word by B-bus target (BG1 / BG2 scroll, the fixed colour, the windows' pairs, the matrix), window 1's edges and BG3's per-line H. `owFrameLinesFill` fills it once a frame in `fieldWorldFrame`, after the world's pass and before the first compose; the 256 view, the wide pass, the taller picture's bands, the mode-7 pictures and the frames between (through `OwNat.world`) read it and no live WRAM table. One fill point is enough: measured with every read compared with the live tables, 9,068,854 reads over 64 runs, 0 differ. It counts in the raster share: records, not intents. The map in (2026-12-22): `CtFrameWorldMap` (`g_frame.world.map`, `owFrameMapFill`, once a frame) holds the latched scrolls, the three tilemaps and the tiles' pixels; `CtFrameWorldView` is one picture of it (its width, the 256 view's column, the rows a taller picture's band moves it by, and the map: the streamed one or the whole world); `CtFrameWorldM7` the mode-7 screens' plane and sprites. Every drawer -- the view, its sub screen, window 1, the frames between -- reads the map a line of a layer at a time (`owMapRow`), and all of them live in `world_pic.c`, which takes no `World`, WRAM or VRAM. One frame of it all (2026-12-25): `CtFrameWorld` (`g_frame.world`, filled by `owFrameFill` in `host_world.c`) holds the parts above, the screen shown (`kind`: the land, the gauge, the world map, the black stretches), its level, the picture's size, and every view of the land with its cells -- the 256, the widescreen's, the taller picture's two bands -- so the placard's search and the wide cells are the filler's and the drawers take a `const CtFrameWorld*` alone (the check `ow-map-edges-wrap-the-same-in-every-view` walks the camera over the torus' edges). The whole world as one map (2026-12-25): `CtFrameWorldLand` (`g_frame.world.land`: 96 x 64 blocks of 2 x 2 cells a layer and what each block is made of, copied from the WRAM once a frame by `CtWorldLandBlocks`, and the camera on them) is what the mods' views are drawn from; none builds cells of its own any more. It is filled only for a picture larger than 256 x 224 or when asked for (`OwFrameAsk.land`). The picture without the mods stays on the streamed cells, which `CT_OWLANDCMP` sets beside the whole world's (`ow-epoch-over-the-map-edges-vs-oracle`, `ow-whole-world-is-the-streamed-map-in-the-demo`) | the map is cells and pixels in the SNES's own form (tilemap words), drawn per pixel with priorities, windows and math in one pass: a backend of another kind wants the metatile grid and the layers apart. The render path's own state: the lead's pose bookkeeping (`owDescPrev`, `owFlip*`, read with `CtWorldLeadBlock` from WRAM; only traced: the atlas drawer that used it went 2026-12-22), `oamTag` / the motion record. No text box on the overworld (the place name and the placard are OBJ, in the sprite part); the menu's fade frames are the brightness row's |
  | The battle's sprites | step 1 in (2026-12-19): the painter (`battle_draw.c`: the combatants, the cloud, the bracket, the hand) records one piece per OAM entry into `CtFramePieces` (its pixels as colour indexes and its RGB row, priority, palette, owner, plot order) plus the priority pass's SNAP / STAMP marks, and `battle_pieces.c` draws the list through plot() and the line limits; the second painter run (the listing walk) is gone. disasm/notes/battle_oam_build.md sec. 6. Step 2 measured (2026-12-19, sec. 7; check-only, no picture change): the pieces against the built OAM drawn through the port's OBJ VRAM image and shipped CGRAM, class by class (tools/battle_pieces_cmp.py, check battle-pieces-vs-built-oam-through-vram-and-cgram): enemy, effect objects, number rows and the cloud identical on every picture of GATO's six cases and the attract's three fights; every piece's colours are its palette's shipped CGRAM row (the shadow's aside, whose only drawn colour is); PC cells, the afterimage, the shadow and the bracket differed by TILES only, the cartridge (--oracle) showing the pieces right and the port's VRAM image short. The image's uploads mirrored (2026-12-19, sec. 7.1): the PC seats' CF/E3F8 group 0 from the `$7E:64AD` mirror (in the entrance between C1/369A's two calls) and CF/E481 per seat, the boot NMI's steps 1-2 (D1/5EC2, D1/5E82, D1/5F02, FF:9CF0, FF:9D30 to words $0060, $0020, $0120 / $0160, $0000, $0100, derived from CC/E000 and measured on the cartridge's frames); now every class identical on every picture of gato-attack and the attract (pc 15/1021 -> 1021/1021, shadow 0/9 -> 9/9, bracket 0/440 -> 440/440, trail 0/29 -> 29/29; picture unchanged, port_ab 0 differ); marle-heal's first 13 pictures differ in pc where the PIECES are wrong (the cartridge shows the field's tiles under the seat until the ladder's first ship). Step 3, the source switch (2026-12-20, sec. 8): the builder runs on the picture path and every recorded piece takes its OAM entry's tiles (the OBJ VRAM image), colours (the shipped CGRAM row), palette and priority (`src/app/field_bpieces_oam.c`), the list's order, owners and SNAP / STAMP marks staying the painter's; port_ab 0 differ over the attract; marle-heal's b60-b72 now the cartridge's (pieces-vs-cart 409 -> 0 px). The run-off's fade measured identical and switched; left the painter's: a corpse's dissolve (MEASURED wrong from the OAM: the image lacks CD/3ED2's per-level packets), the status icon (unmeasured) and the port's own fallback hurt flash. Step 4, the storage (2026-12-20, sec. 8.1): the shipped OAM is published as the fight's `CtFrameObjs` (the field's part, shape unchanged: 128 entries, tilePx = the 512 names of the OBJ VRAM image, OBSEL 00's layout; pal = the shipped CGRAM's OBJ rows; sizes 8 / 16) and each switched piece points at its entry (`CT_PIECE_SRC_OBJS`); `battle_pieces.c` draws its pixels, colours, palette and priority from there; the piece list stays the side record (order, SNAP / STAMP, plot order, place, kept priority, owner); port_ab 0 differ. The dissolve (2026-12-20, sec. 9): the NMI hands the OBJ VRAM image CD/3ED2's level packets (each own tile of the corpse ANDed with CD/010A's masks of every call its packet shipped, `battleObjDissolveLevels`), and the class is drawn from the OAM: the Roly Rider's dissolve, every picture -2..+45, 0 px from the rule's cartridge (before, from the OAM: 31 of 48 off, up to 628 px), its 344 pieces in `CtFrameObjs` (battle-pieces-roly-dissolve-from-the-oam-vs-rule-cartridge); port_ab 0 differ (the attract dissolves no corpse) | a WRAM-seeded fight has no image at all (`CT_SEED_VRAM` gives one) and draws the painter's pieces; measure the icon (its fixture with an image is a route leg, 119), then build the list from the OAM alone (dropping the painter's pixels; the side record shrinks to the marks), then one backend for the field's and the fight's `CtFrameObjs`. Left out for now (2026-12-24): the painter only listing the pieces, without making their pixels (the picture takes them from the OAM already). It comes back after the HUD strip and the message window share one drawer, with a count of the checks that still read the painter's pixels (the fights seeded from WRAM alone have no VRAM image) |
  | The stages (`seq_pic.c`: the race, entries 3-7, the endings, the gate warp `seq_gwarp.c`) | the frame is walked, then drawn, since 2026-12-22 (`CtSeqPicStep` keeps each line's setup and registers and leaves the sprite flags and the OAM address the stage's code reads; `linesDraw` changes nothing in the picture image). Before it (2026-12-20 survey): each stage already draws from a picture image of its own, `CtSeqStagePic` (`g_stagePic`: VRAM, CGRAM, OAM, the register bytes `$2100-$213F` with the hardware's latches, INIDISP among them, the HDMA channels and HDMAEN), which its native code fills the way the ROM fills the PPU; the compositor (`CtSeqStagePicStep`, then `CtSeqStagePicDraw`) reads that image and nothing of the engine's: the HDMA tables are read once a frame, after the stage's code, into per-line records (`CtFrameStageLines`, filled by `CtSeqPicLinesFill`, 2026-12-24; disasm/notes/seq_picture.md sec. 10); the mods' records (`CtSeqPicRec`: each line's registers as drawn and the OBJ table, the frames between) are already a per-frame snapshot of it | the stage's picture image as a frame part (a `CtFramePalette` / `CtFrameScreen` view of `CtSeqPic.cgram` / `r[0]`) renames storage the compositor already owns and gains no reader: not done. The per-line records are register writes, not yet what they mean (the road's matrix, the curtain, the water's table). The gate warp's CGRAM (`field_frameloop.c`: `g_stagePic.p.cgram` seeded from the WRAM's CGRAM page `BR_CGRAM_LIVE` at the warp's start) is an upload, logic. The host keeps `g_hostSeqMem` (= `&g_stagePic.p`) for the frames between and the widescreen's sides (`g_seqPicWide*` / `g_seqPicTall*` / `g_seqPicArt`: mod globals the host sets around a stage's frame, `stageWideBegin`) |
  | The window wipe (C3/01E4, `wipe.c`), the curtain | the rows in (`CtFrameWindows.wipe*`, above) | the field's fill and draw are apart since 2026-12-21: `fieldWipeFill` (`field_state.c`) reads the C3 tables from the live WRAM and runs the routine once more on a copy (`CtWipePeek`, the next C0/22D8's look-ahead), `fieldWipeDraw` draws the rows from the part alone. Left: that look-ahead is the game's logic, run beside the picture; the overworld's rows are filled once a frame since 2026-12-21 (`owWipeRowsFill`, after the line records), and `owWindow1Pass` only draws, leaving the recorded rows to the assembly; what the wipe is stands beside the rows (`CtFrameWindows.curtain`, above) |
  | The title and the credits (`title_pic.c`, `title_intro_mods.c`; filled by `title_intro.c`) | in (2026-12-22): `CtFrameTitle` (`CtTitleIntro.pic`) holds the layer setup the tasks write (BGMODE, TM / TS, the map and tile bases, the colour math's layers), what the vblank hooks latch (`$2100`, OAM, CGRAM, BG3's offset words, and `CtFrameTitleMove`: the matrix and BG1's scroll), VRAM, and what the options read beside it (the ripple past the table, the logo's slide). The drawer is a file of its own and takes no machine; the host keeps the part's pointer and, for the frames between, the last frame's `CtFrameTitleMove`. Neither sequence uses HDMA, a window, the fixed colour or half colour, so the drawer's walk over HDMA tables, its window tests and their test mode went away: one set of registers a frame, no raster program. The title's sprites have names beside the OAM since 2026-12-24 (`CtFrameTitleFigs`: the clock's halves, HRONO's letters, the hands, the lines of text, each with its place and its entries; filled where the tasks draw, latched with the OAM), and the drawers take them from there: one sprite evaluator for both, the widescreen's copyright block found by its name; only the credits' letters, which are text, are read from the OAM | left out until an art pack for the title asks for them, since nothing would read them: the logo, the pendulum and the credits' text by name, and the logo as cells in place of the VRAM image. The flow's reads of `$038D` (`field_flow.c`: `seqBri0`, `seqFadeAt`) are logic |
  | The menus (`menu*.c`, `field_menu*.c`) | the screen's draw reads and draws only, since 2026-12-22: `fieldMenuScreenDraw` takes a const `FieldMain` and the renderers a const WRAM image; what a frame leaves for the next one (the TIME cells `CtMenuClockCells`, the exchange's wave, the one-frame holds) is `fieldMenuDrawBegin` / `fieldMenuDrawDone`. the level as drawn in (2026-12-20, storage-only; the brightness row): the shell's frames and the close's fade fill `CtFrameScreen` and dim from it (were `FieldMain.menuBriPic` and `menuBri` read by the apply) ; the Item screen is the first one described as widgets (2026-12-22): `CtFrameItemMenu` (the list's rows, the line of text, the hands, the scroll bar, the target overlay's members, the equipment's panel), filled by `menu.c` `CtMenuItemFill` from the WRAM image and a `CtMenuItemState`, drawn by the new `menu_pic.c` `CtMenuDrawItem`, which gets no WRAM; the ribbon's preview of it is the same part, and every list's scroll bar is `CtFrameScrollbar` ; the other screens followed the same day, each a part, a fill in its own file and a drawer in `menu_*_pic.c` that gets no WRAM: Equip/Status with its slides and preview (`CtFrameEquipMenu`), Tech with the target overlay (`CtFrameTechMenu`), Form and the exchange with reserves (`CtFrameFormMenu`, `CtFrameExchMenu`), Config (`CtFrameConfigMenu`), the battle-mode selector (`CtFrameAtbSel`), Save, its prompt and Load (`CtFrameSaveMenu`), the shop (`CtFrameShop`), the naming screen (`CtFrameNaming`, `menu_name_pic.c`); a member's box is one shared piece (`CtFrameMenuPanel`), and the setters that steered a picture before it was drawn are fields | (since 2026-12-31 the windows' colours and the weapons' are in the parts, `CtFrameMenuWindows` / `CtFrameMenuWeapons`, the exchange's and the shop's parts hold copies, and the drawers lay the chrome); the CGRAM shadow has no ship point in the port (C2/86BF's DMA is not modelled), so a palette part would be filled from the same reads; the entry and resume fades scale `menuFb` (the brightness row); `menuFrozen`, the close's held picture, is the game holding its own last picture |

  A step is checked port against port before the suite: the build of main and the build of the branch run the whole
  attract (`--scene 433`, 9,000 frames) and every second presented picture must be byte-identical. `tools/port_ab.py <A.exe> <B.exe>`
  does it.
- **The raster share is a ratchet:** how much of a frame still travels as a raster program. It only goes down, and it
  is the honest measure of what an HD backend cannot draw yet.

### Seam 3 -- sound: the mailbox

The ROM already has the seam: every sound post is `JSL C7/0004` (59 sites) with a command (song, effect, volume, fade).
- The core emits `SoundCmd`s at those sites.
- The backend is the SPC driver in C (`src/sound/`, unchanged, priced on SPC time under the rule).
- An arranged or orchestral backend (a mod) takes the same commands.

This is the smallest seam: `audio.c` already almost has it.

Input already has its seam (the pad word, `field_pad.c`), and so do the platform's files and window (`present.c`, the
launcher). They need no phase.

## The phases

Each phase is a series of PRs, each left for review. **Gate** is what must hold for a PR to be mergeable. **Ratchet**
is the check that keeps the phase's progress from going back.

| # | Phase | Scope | Gate | Ratchet | Size |
|---|---|---|---|---|---|
| P0 | **Ground** | `tools/layer_check.py` (the include rules, today's violations as the baseline; **in**, 2026-12-15: check `layer-check-ratchet`, `tools/layer_baseline.json`); the measurements below as a check; F11 (one VM) finished first, so the field's state moves once, not twice | the suite as today | violations, raw-offset count | S |
| P1 | **Names over the image** | every WRAM byte the port uses gets its map entry and an accessor; code reads `st->party.charId[seat]`, not `mem[0x2980+seat]`. **Storage does not change**: the accessors index the same 128 KB. Subsystem by subsystem: battle (finish `BR_*`), field objects, camera, menus, world, stages | the whole suite identical; the sweeps' and shadow's outputs identical | raw-offset count per file, down only | L |
| P2 | **One truth per byte** | the field VM's C copies go: `fx/fy`, `mode`, `b00`, `coll/collMap`, `c1C81`, `mspd`, `cycles` read the image through P1's accessors; render-only state (`folMoving`, `vecMove`) moves to the frame. **Done** (2026-12-23): F11 (#432), then `mode` and the position, whose one storage is `$1100,X` and `$1800` / `$1880,X` | `--vmdiff`, `--vm` 512 scenes, the playthrough on the cartridge's clock, unchanged | the `CtScene` fields that mirror an address (from the map), down only | M |
| P3 | **The frame, field first** | `Frame` + the reference backend for the field; then the battle, the overworld, the stages, the title, the menus; the mods move onto it. **Begun** (2026-12-18, `src/core/frame.h`): the field's sprite pass reads `CtFrameObjs` only (the pieces after the OAM placement, the OBJ tiles and palettes), and the field's window rows live in `CtFrameWindows`; the map's composed canvas and its crop in `CtFrameMap` (2026-12-19, still a raster). The object list above the OAM placement is in, the field's and the fight's (2026-12-23); the text box (2026-12-21) and the field's windows -- the circle, the quad, the curtain, the overworld's curtain too (2026-12-24) -- are in as intents, the windows still drawn from their rows; the caption plane and the palette are storage-only (2026-12-19). Left in the field: the map still handed out as a raster to the 256 view's readers (its layers are grids of cells since 2026-12-23), the sprites' colour-math state built from the map's bake, the level shipped at the NMI's place. A fight's lines -- the arena's scroll, the mosaic, the screens, the colour math, the effects' windows -- are in as `CtFrameFight` (2026-12-25), filled once a picture (battle_fx_lines.c `CtBattleLinesFill`, one walk of the eight HDMA channels in place of three) and read by every drawer, the mods' too; its HUD and message box still read the tables. Left past the field: the fight's painter's side record, the overworld's map as cells in the SNES's form, the stages' HDMA programs (records a line), the title's tilemaps, the menus' chrome: the rows of the table above | pixel-identical on every picture check and every leg's end picture; mod checks (widescreen, frames between) unchanged | compositors left, raster share, down only | XL |
| P4 | **The sound seam** | `SoundCmd` at the 59 post sites; `audio.c` as its backend. **First step in** (2026-12-18): one `CtSoundPort` (`src/core/sound_port.h`) replaces the four per-engine sink types (the field VM's, the battle's, the title's, the overworld's JSL hook), with the engine's timing context in `CtSoundAt` and the staged command readable as `CtSoundCmd`. **Done** (2026-12-23): no file of the game's own layers includes `audio.h` (`tools/layer_check.py` keeps it so); what calls `audio.c` directly is the host, which owns the backend. The post sites stage their command in the mailbox (`$1E00-$1E03`) for good: its arguments are sticky (many posters leave `$1E02` / `$1E03` as they are, and a song load rewrites both), so a command passed by value would lose what the ROM keeps | the sound checks and the playthrough identical | -- | S |
| P5 | **Typed storage, where needed** | **Open, by steps** (2027-01-02, for the final goal; until then it waited for a mod that needed it, disasm/notes/p5_storage_survey.md). First the views (`src/core/state/`): code says `sheet->weapon`, and one function alone knows where the sheet lies. Then a pilot moves the characters' sheets into storage of their own behind that function, and what it costs and gains says how far the rest goes. The codec carries it to and from the 128 KB | `decode(encode(s)) == s` and `encode(decode(w)) == w` on every recipe state and every route leg (the scratch bytes excepted by proof); the shadow and the sweeps through the codec, identical | bytes typed vs total | L per subsystem |
| P6 | **The extension surface** | asset overrides keyed by the frame's ids (a sheet and frame, a metatile, a palette): HD sprite and tile packs from the player's own files, as the Steam margins are; a proof-of-concept HD backend as a mod. **Begun** (2026-12-22): the field's sprites carry their ids, and a figure can be drawn from other art on the enlarged picture; the steps are below | vanilla untouched (`settings` absent = today's bytes) | -- | M |

**P1 and P2 are worth doing on their own.** They give readability and remove the "two copies" bugs even if nothing
after them is built. P3 is where the modding benefit starts. P5 is only needed for remakes that change the game's
limits.

## P6, step by step

The game keeps composing its 256-wide picture as today. A pack acts only where that picture is enlarged for the screen
(`src/app/host_present.c`, `hostUploadPictureAt`), and only with the option on.

1. **Ids on the field's sprites -- in** (2026-12-22). A placed piece says which sheet (`CT_ASSET_SPRITE`'s id), which
   frame of it (the facing is part of the frame) and which 16x16 unit it is; -1 = nobody knows. `CT_IDCHECK` compares
   them with the live pixels: every visible figure agrees, in the attract demo (76,154) and in the first 120 frames of the
   512 scenes (160,794). Checks `field-sprite-ids-*`.
2. **A gate that sees the enlarged picture -- in** (2026-12-22). `tools/port_ab.py --uploaded` compares the pictures as
   they go to the screen (`CT_UPSHOTS`), 4x by default, between two builds or between two settings of one. The other
   modes take the frame before it is enlarged: a fault planted in the enlargement showed in this one only.
3. **The HD drawer, proved without a pack -- in** (2026-12-22). `src/mods/hdraster.c` draws the replaced figures again on the
   enlarged picture; `src/app/field_hd.c` says which they are and where they show. Its art comes from the sheets themselves:
   unchanged, the result has to equal the plain enlargement; with opaque and clear swapped, or all clear, it has to equal
   the same art drawn by the vanilla pass and then enlarged. Those two prove the masks and the picture behind a figure,
   which an unedited pack never shows. In the attract demo and in the 512 scenes no picture differs. A probe only
   (`CT_HDART`), on the 256x224 picture with no frames between. Checks `field-hd-art-*`.
   What the comparison cannot say: both runs decide alike which figures are replaced, so a figure wrongly left out shows
   only in the counts the checks pin; the test art is the sheets' own, so finer art and the pack's lookup were step 4's to
   prove; and a figure may change between a pack's art and the ROM's from one frame to the next, as the reasons to refuse
   it come and go. Where a colour window decides which sub-screen sprites show (scene 057,
   disasm/notes/field_caption_plane.md sec. 10), the frame keeps the ROM's art.
4. **The first pack -- in** (2026-12-22). A folder of pictures, one a frame of a sheet, stands for the figures of the field
   ([ART_PACKS.md](ART_PACKS.md); `src/mods/artpack.c`, `src/mods/png.c`): up to four times the resolution, indexed in the figure's own
   sixteen colours, so its fades and tints apply. The game writes the player a pack of its own art to start from. The proof
   has two halves (`tools/artpack_check.py`). A pack of the unedited art gives the plain game's picture: the attract demo
   (1,819 pictures) and the 512 scenes. A pack of random pixels at 2x gives, pixel by pixel, what the vanilla sprite pass
   draws when each of its four pixels in turn stands for the game's one: every place, mask and priority of finer art. Checks
   `art-pack-*`.
5. **More than sixteen colours -- in** (2026-12-22). A picture that did not keep the figure's palette shows the colours it
   has, and may be part transparent. Its pixels still follow the game's changes of that palette, each as the nearest of the
   figure's colours goes. Unedited art saved in full colour gives the plain game's picture over the attract demo and the
   512 scenes, whose figures' palettes do change. Checks `art-pack-*`.
6. **The frames between and the picture's sides -- in** (2026-12-23). A figure the widescreen's sides draw themselves takes
   the art too, behind the map and under the priority foreground by the view's rules. For the frames between, the frame is
   made once without its replaced figures, and their art is laid at each figure's place at that moment, over what is behind
   them; that holds for both ways a frame between is made (from the map's layers, and by moving the picture's pixels).
   The gate is step 3's with a moment and a widescreen in the case: the 512 scenes between frames, at 16:9 and at 21:9, 20,022
   pictures and 257,198 figures (15,784 in the sides), none differs. The lines *The display's* picture adds above and below
   the view are two pictures of their own, drawn from the sheets with what is behind and in front of their sprites; one
   decision covers the view, the sides and these lines, so a figure across the view's edge is replaced whole. The same gate
   on three taller screens, one of them between frames: 13,878 pictures and 184,492 figures (30,590 in those lines), none
   differs. Checks `field-hd-art-in-the-widescreen-s-sides`, `field-hd-art-in-the-extra-lines`,
   `field-hd-art-between-frames`, `art-pack-*`.
7. **Fights -- in** (2026-12-23). A combatant's cells are the field's own units, so a pack drawn for the field serves here.
   Each piece of a fight's picture names its sheet, frame and unit, on the boot's pictures and on a lost fight's held one
   too; `src/app/battle_hd.c` says which figures are replaced, what stands before them and the light they stand under
   (disasm/notes/battle_oam_build.md sec. 10). The gate is step 3's: 190 runs over the fights at hand, 18,966 pictures, and the
   attract demo, 256 wide and 16:9, between frames too. What differs is the reference's (issue #444, and the brackets and
   numbers of a lost fight between frames), and is pinned by nothing. Left with the ROM's art: a corpse that dissolves, two
   colour maths on one pixel; effects, shadows, numbers and cursors have no art of their own in a pack. Checks
   `field-hd-art-in-fights*`, `field-hd-art-in-a-lost-fight`, `art-pack-in-fights`, `field-sprite-ids-in-a-fight`.
8. **Tiles** (2026-12-24). The ids came first. A character of the map says which packet of the ROM it is of,
   and its place there; -1 = nobody knows. The id is the character's, not the cell's, so a cell a script changes takes the
   new tile's by itself, and an animated tile names the picture it shows at the moment. `CT_TILECHECK` reads each visible
   cell's art again from the ROM by its id: none is wrong in the attract demo (5,532,734 cells) and in the 512 scenes
   (40,387,201, of which 21,226 have no id). The survey, the choice of the unit and what the pack has still to decide:
   disasm/notes/field_tile_ids.md. Checks `field-tile-ids-*`.
   Then the pack's scenery: a sheet a packet, indexed (`src/mods/artmap.c`), drawn by composing the map a second time, at the pack's
   scale, by the frame's own steps (`src/app/field_maphd.c`, `src/mods/maphd.c`). A pixel of the enlarged picture takes that art where the
   finished frame shows what the same steps give with the game's own art; so whatever is drawn over the map keeps its place
   without being named, and an unedited pack is the plain picture by construction. That the finer art lands right is shown by
   random colours at 2x against the game's own drawing of one point in four (`tools/artmap_check.py`): the 512 scenes in the display's picture, 1,024 pictures, no pixel out of place. Left with the
   game's art: what shows through a figure the scene mixes with the map, a fight's mosaic, the Steam margins, the overworld and
   the `$C3` stages. What of a figure stands behind the map follows the game's shapes. Colours of
   their own, a picture a palette row, follow the palette as the figures' do (`src/mods/tone.h`). Checks `art-pack-scenery-*`.

A figure is drawn from a pack whole or not at all: every piece's live pixels must equal its unit first, so a wrong id
shows the ROM's art, never a wrong character. One that takes the colour math (palettes 4-7), or lies under a sprite that
does, keeps the ROM's art too. Art outside a frame's 16x16 units needs the object list above the OAM
placement (P3).

## Version 1.1: the rest of it

Owner, 2027-01-01: 1.1 is the complete decoupling and the code put in order, and the packs (ROADMAP X15). Measured that day on 7fab44a7:
394 of 449 sources lie directly in `src/`; 22 rule crossings and 876 raw offsets; `main()` of `src/app/field.c` is 1,993 lines; five
sources are over 3,000 lines; the host layer, which the rules exempt, is about 25,000 lines and holds rules of the game (the X menu,
collision, chests, the room's load, a fight's entry and exit).

| # | Step | Proof |
|---|---|---|
| 1 | The tools see sources in any folder; an A/B of two builds that compares memory, sound and pictures a frame, over the attract and recorded pads (menu, shop, save, world, a fight); a 1.0 F5 state and a battery save made by a recipe, loaded from here on; ratchets for the length of functions and files and for shared globals | the tools' self-tests |
| 2 | One table for the player's options | a 1.0 settings file read and written back the same |
| 3 | Before the move: includes nobody uses, dead functions, `input.h`'s twin in `snes/`, F5 / F9 and the pad out of the oracle's files, a stage's image apart from its drawer | identical code; the A/B |
| 4 | `src/` in folders by layer, core by part of the game, each host file with a destination; one source list a folder | identical code; the oracle's program the same |
| 5 | Names for the script instructions and the ROM's tables | identical code |
| 6 | The game's rules leave the host for the core | the A/B, the area's checks |
| 7 | The cartridge's timing behind one interface | the A/B, the prices printed |
| 8 | No emulator in the released program, F5 / F9 kept | the A/B between the two builds; the route with no ROM |
| 9 | The loop: phases by name, probes outside, `FieldMain` by subject, one end of frame, one place that says the mode | the A/B, the quick tier |
| 10 | Drawing out of the rules (spell effects, the fight's strip, the menus), then one `CtFrame` and one drawing entry | the A/B, the pictures' checks |
| 11 | A fight's figures handed over as a list, beside the painter | both lists compared |
| 12 | `battle.c`, `move.c`, `battleAscOp`, `CtSceneTick` in parts | the sweeps, the A/B |
| 13 | `docs/MODDING.md` (done, check `modding-guide-names-the-code`): a question a line, to the data, the rule and the drawer, held by a check | the check |

**Done so far (2027-01-01).** Step 1, with the 1.0 states and save since 2027-01-02 (`tools/release10.py`) (the lengths and the shared variables: `tools/size_check.py`); step 2; step 3: 998 includes and 35 functions out,
every header compiles by itself (`tools/header_check.py`), the stages' screen (`seq_screen.c`) apart from its drawer. The stages' own files
hand over registers and memories, not pixels, so they are the game's: the rule crossings went from 22 to 6, none of them in the core.
Step 4: 398 files in folders, the same compiled code file by file; the layer is the folder; one list a folder in `CMakeLists.txt`, which `ct.exe`
and the game share. `src/data_revision.h`, `src/datapack.h` and `src/seq_xlat.h` stay in `src/`: the generators name them there, and their text is
what the player's data is stamped with. The host files' destinations are decided as steps 6 and 9 reach them.
The sound effects and their export, the first of the packs in between, are in too: a file plays in place of the voices of the game's effect
(`src/sound/keep_music.c`), and the files of a pack have one source (`src/mods/artfile.c`).
Step 5: about 770 instruction codes and sub-codes and about 240 ROM offsets by name, each with what it does; the same compiled code file by
file. Left as numbers: 16-bit addresses inside a bank given to a helper (`owRomW`, `E4W`), and the codes in the Python tools.
Step 6: the lead's step and collision, the room's map, its VRAM image and its interrupt, the doors, chests and
exits, the pad latch, the menus' input, sounds, tilemap buffers, opening and closing, the pause, the defeat and the
room's entry, a fight's start and return, and the world map's load, costs and run are in `src/core`. Left in the host:
who may act in a frame (the gates of `field.c`'s loop, step 9) and the gate warp's flow-only machine (a diagnostic).
Step 7: the frames a load takes are `src/core/load_clock.c`'s, a fight's end `src/core/battle/fight_end.c`'s, the conversions between cycles
and frames `src/core/timing_rule.c`'s; whether a run keeps the cartridge's timing is asked of `src/app/host_clock.c` alone. What the
sound processor itself costs stays with the audio (`src/audio/audio.c`).
Step 8: the released program is made of the game alone. The emulator stands behind two headers (`src/sound/reference.h`, `src/app/field_lock.h`);
the checks' build links it there (`CT_REFERENCE`), the released one, Android's and the Switch's link `src/app/no_reference.c`. No file of the
game includes `snes/` or `src/verify`, and `tools/layer_check.py` accepts no exception any more.
Step 9: `main()` was 1,993 lines; it is the start in three parts and a loop that reads as the frame's order, a line a phase.
`src/app/field.c` went from 3,800 lines to 540: the phases are in `frame_input.c`, `frame_room.c` and `frame_picture.c`, the test's probes in
`frame_probes.c`, the clock, the window and the presents in `host_pace.c`, `host_screen.c` and `host_present.c`. The run's state (`FieldMain`)
has its 250 loose fields in nineteen named parts. Every frame, a room's, the overworld's or a menu's, ends in `frameClose`; what the game is
doing is asked of `field_main.h` (`runMode`, `roomHasFrame`, `worldHasFrame`, `menuHasFrame`, `stageHasPicture`), and the menu's, the fade's
and the destination's stages have names instead of numbers. Over 300 lines and not an instruction set, for the steps that reach them:
`CtSceneTick`, `battleAdvanceAction` (12), `fieldBattleCompose` (11).
Step 10: no file of the rules draws a pixel. `battle_effects.c` (3,560 lines) is five files by subject, its drawing in `src/render/fight_fx.c`;
`menu.c` (1,820) is five and `src/render/menu_draw.c`. The frame is one struct, `g_frame` (`src/core/game_frame.h`), where ten globals of six
files were; a menu's screen is filled into it and then drawn (`CtMenuPictureDraw`), as the room and the overworld were. `frameDraw` is the
entry to the three; the stages and the title, which own the whole screen, keep their drawer (`seq_pic.c`, `title_pic.c`).
Step 11: a fight's figures are a list, `g_fightPic.figs` (`src/render/fight_figures.h`), made with the rest of the fight's part of the frame
(`src/app/field_fill.c`) before anything is painted: the combatants in the ROM's order, then the cloud, the bracket and the hand, and whose
pieces move together. The painter, the art pack and the widescreen's sides read the list. `battle_draw.c` (2,150 lines) is seven files by
subject, and `fieldBattleCompose` (351 lines) sixteen named steps. The list still carries the pixels the recorder made, for the fights the
checks seed without a VRAM image.
Step 12: `battle.c` (6,493 lines), `move.c` (6,426), `ct_vm.c` (3,080) and `battle_script.c` (2,464) are forty-three files by subject. The
room's tick, an action's frame and the fight script's instructions are named steps and families. No function of the game has over 300
lines but five instruction sets, named in `tools/size_check.py`; it holds them there, and keeps the variables the headers share from growing.

The packs go between: sound effects and the exports after 4, texts after 10, the techs' art after 11.

**Tests.** Steps 1 to 5 run no game. From 6 on, [TESTING.md](TESTING.md) asks for the whole route at each merge that moves a fight, a load, the
pad or the script machine: the pull requests of a step are joined first, and the route runs once a step. The full suite runs once, at the end.

**Done, when a command says so:** no rule crossing; the layer read from the folder; no rule of the game in the host; one end of frame; no
function of the game over 300 lines but a switch over an instruction set, each named with its reason; no `snes/` nor `src/verify` in the
released program; every source in ARCHITECTURE.md.

**What stays SNES-shaped:** the 128 KB image, which the ROM's scripts address by number; the save's format; the reference renderer and its
registers a line; the order of sound, rules and picture in a frame and the length of the loads, which the rolls depend on; the fight's
painter, beside the list.

### The five parts

The list of what was left for after 1.1 is in 1.1, by the owner's decision of 2027-01-01. They land in waves; a wave ends in one join, where all
of it is compared with the program of the wave before.

| Part | What it changes | Where it stands (2027-01-02, after the first wave) |
|---|---|---|
| The state by name | Names for every byte, then views over the records, then the pilot of P5 | The names are in, 77 offsets left in the fight. One view: the character's sheet, used by two menus |
| The fight's figures | The painter draws from the list; what recorded the sprites goes | The dead code is out |
| One script machine | A room's script runs in one place, on one copy of its state | One function moves an object, one says who takes part in a frame. Who runs, and in which order, is one function graded against the original (`ctRoomQueueBuild`); the game's own tick still has a second one |
| A file format for F5 | Named parts, for the dump of a struct that fixes its layout for ever | The container is in, and the game does not use it yet. 1.0.0 wrote fifteen files that every later build must go on from as it did (`tools/release10.py`) |
| The prices | How long a load keeps the picture black, without walking the original's instructions | Measured (disasm/notes/load_frames_table.md): a table gives the length of each of the 277 world loads tried, and of 78.7% of the rooms'. The worlds, the menu and the stages go to a table; **the rooms keep their walk**, since on 47 of the route's legs another length is another game |

Also in the first wave: the replay of the cartridge's sound stores, a check's business, is out of `audio.c` (`src/verify/apu_tape.c`), and the
clock of the sound driver's calls has a file of its own (`src/audio/c7_clock.c`).

**What was measured at the join (2027-01-02).** The program before the first wave against the one after it: the route's 223 legs, 5,763,742
frames, the same memory, sound and pictures in all (`tools/legs_ab.py`); the demo's 4,546 pictures and 601 of the widescreen's the same
(`tools/port_ab.py`). The cartridge's own program did not change (`tools/oracle_same.py`).

## What stays SNES-shaped on purpose

- The ROM's scripts and their address space, behind the bus. The vanilla game runs the original scripts.
- The save format (the cartridge's SRAM), so saves stay interchangeable with the cartridge.
- The reference backend, which *is* a raster renderer: it is the truth's picture.
- The oracle and every harness: they speak WRAM through the codec.
- The timing rule (CLAUDE.md, the zelda3 model). The tick is one logic frame; the frame seam does not change when
  anything happens.

## Risks

- **Size.** P1 touches about 16,000 sites. It must be mechanical (generated accessors, one subsystem per PR) or it will
  not finish. A half-named codebase is worse than either end, so the ratchet blocks new raw offsets from day one.
- **Collisions with the work in flight.** The G1 legs, F11 and X4 touch the same files. P0 asks for F11 first. P1's
  PRs go one subsystem at a time, so they rebase quickly.
- **Performance.** Accessors are inline and the frame is a few KB per tick. No measurable cost is expected; P0 adds a
  frame-time measurement anyway.
- **The frame missing something the lowering needs.** The pixel-identical gate catches it, and the raster program is
  the declared fallback. The frame must never be "made to fit" with a guessed value: if the lowering needs a value,
  the frame carries it.

## Decisions for the owner

All four were answered on 2026-12-15 ([DECISIONS.md](DECISIONS.md)):
1. **When:** before 1.0.
2. **How far:** to P6.
3. **The UI:** widgets, structured as the ROM's own UI machines, never a layout drawn to look right.
4. **The module order:** field, battle, overworld, stages, title, menus.

## Measurements

Run from the repository root. These are the baseline numbers on this page.

```
grep -oE "\[(0x[0-9A-Fa-f]{3,5})( *\+[^]]*)?\]" $(git ls-files "src/*.c") | wc -l       # hex indexes (about 16,000)
grep -oE "\[0x[0-9A-Fa-f]{4}\]" -H $(git ls-files "src/*.c") | cut -d: -f1 | sort | uniq -c | sort -rn | head
grep -oE "\b[rw](8|16)\([a-z]+, *0x7[EF]" $(git ls-files "src/*.c") | wc -l            # r8/w8 by address (about 500)
grep -o "mem\[0x[0-9A-Fa-f]*" src/core/battle/*.c | wc -l                   # the battle's raw offsets (about 340)
ls src/core/stages/*pic.c                                                          # the stage pictures (8)
```
