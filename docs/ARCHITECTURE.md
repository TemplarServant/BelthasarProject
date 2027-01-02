# Architecture

This page describes how BelthasarProject is put together: the programs, the source files, how data flows from your ROM
into the engine, and how each subsystem is organised. For the build itself see [INFRA.md](INFRA.md). For how
behaviour is derived and checked see [METHODOLOGY.md](METHODOLOGY.md).

## The programs

`CMakeLists.txt` builds these executables into `build/`. Three more are not listed: `ct_oracle.exe`, built with `ct.exe`, is
`src/verify/main.c` with only the oracle modes (`--peek`, `--monitor`, `--hdma`, `--fb`, and `--serve`, the oracle kept in one
process for `tools/ctlib/oracle_session.py`); its bytes key the suite's oracle cache, which caches the first four. The
optional `ct_tables_proof.exe` (`tests/tables_proof.c`) is built only when named (`python tools/gen/tables_proof.py`), and so is
`ct_player_files.exe` (`tests/player_files_ask.c`, for `tools/player_files_check.py`).
The Android app builds the same sources as `Belthasar` into `libmain.so` (`android/CMakeLists.cmake`,
[ANDROID.md](ANDROID.md)), the Switch build makes a homebrew `.nro` of them
(`switch/CMakeLists.cmake`, [SWITCH.md](SWITCH.md)), and a macOS build adds the `src/platform/macos_*.m` files
([MACOS.md](MACOS.md)).

| Program | Sources | What it is |
|---|---|---|
| `ct.exe` | `src/verify/main.c` + `src/verify/harness_*.c` + the engine + `snes/*.c` | **The oracle harness.** Headless. It loads your ROM into the vendored LakeSnes core (the *oracle*) and runs the original game next to the C engine: lockstep differentials (`--vmdiff`), the 512-scene check (`--vm`), micro-execution sweeps of single ROM routines (`--sweep*`), RAM probes (`--peek`, `--monitor`, `--read`, `--followvm`), savestates. Always built; needs no SDL. |
| `Belthasar.exe` | `src/app/field.c`, `src/app/field_modes.c` + the engine + the frontend | **The game.** SDL2. Boots like the cartridge (`--boot`), runs the field, battles, menus, overworld, title and attract, plays the sound, and carries the F1 overlay and the mods. Its many headless flags (`--selftest`, `--battletest`, `--menutest`, `--walkscript`, ...) are what most regression checks drive. The released program holds no emulator. The one the checks run does (`CT_REFERENCE`, `CMakeLists.txt`): `src/verify` and `snes/*.c` beside the game, for the reference SPC700/DSP (`CT_AUDIO_SPC=ref`), the states a check starts from (`CT_AUDIO_SEEDSTATE`) and the oracle running next to it (`CT_FIELDLOCK`). It runs no translated program. |
| `ct_world.exe` | `src/verify/ct_world.c`, `src/core/world/world.c` | An overworld viewer: walks the lead over the world map with the C mover and camera. A development tool. |
| `ct_viewer.exe` | `src/verify/viewer.c`, `src/render/scene.c` | A field-scene browser over `ct_assets.dat` (`--datonly`) or the ROM. A development tool. |

The three SDL programs are built only when SDL2 is present (`third_party/SDL2` on Windows, the system package on
Linux).

## Data flow

```
your ROM (verified: src/assets/rom_verify.c, tools/ctlib/rom.py)
   |
   +--> assets/extract_assets.py --------------------> ct_assets.dat ----------+
   |       (lz.py, gfx.py, maps.py, sprites.py, text.py, script.py)            |
   |                                                                           v
   +--> oracle (ct.exe) + recipes --> oracle states --> tools/gen/*.py --> src/data/*.h --> compiled
                                                      \-> tools/gen/xlat.py --> src/xlat/*.c   into the
                                                                               (ct.exe only)   engine
```

- **`ct_assets.dat`** is one container (`CTAS` magic, a directory of typed entries) that holds everything the game
  reads at run time, so `Belthasar` needs no ROM ([ROM.md](ROM.md#the-rom-free-runtime)): scene palettes and headers,
  tilesets, maps, palette animations, sprites (graphics, assembly, palettes), strings and dialogue, the font,
  decompressed scene scripts, actor tables, collision and exits, and the LZ streams and tables of the battle, the
  menus, the overworld and the sound. `ct.exe --datverify` checks that a scene rendered from the container matches one
  rendered from the ROM.
- **`src/data/*.h`** (31 headers) are tables compiled into the engine: battle animation records and sheets, menu
  chrome, the title sequence's data, the overworld era placard, and so on. Each comes from a generator in
  `tools/gen/`, run by `tools/setup.py` from the manifests `tools/gen/manifest*.json`. They are ROM-derived and are
  generated locally (see [ROM.md](ROM.md)). The engine includes each one through `src/tables/` (tracked, no data; see
  the source layout below), so the data-free `Belthasar` can load them instead from the table pack the setup writes
  inside `ct_assets.dat` (or `ct_tables.dat` beside it in a developer's tree). The container carries a revision stamp
  of the extractor that made it, and the build the same value in `src/data_revision.h`
  ([ROM.md](ROM.md#the-data-free-belthasar)).
- **`src/xlat/*.c`** are ROM programs translated into C, compiled into `ct.exe` only as references for the native
  stages (see [Translated stages](#translated-stages)).
- **Battery saves** go to `ct_sram.srm`, in the cartridge's own 8 KB layout and checksum, so a save made by the
  engine and one made by the cartridge are interchangeable.

## Source layout

The C sources under `src/`, one line each (a family of files shares a row). The headers mostly match the `.c` names; a few stand
alone: `ct_vbeam.h` (the virtual beam's constants, shared by the oracle and the engine), `ct_owobj.h` (the overworld
ambient-object block layout), `seq_wram.h` (the `$C3` stages' 16-bit WRAM access, one body for every stage file),
`seq_stage_int.h` (private to `seq_stage.c` and `seq_race.c`: their shared state and task-list helpers),
`harness_util.h` (what `main.c` shares with the `harness_*.c` files), `field_vm.h` (what `field.c` calls in `ct_vm.c`
and `scene.c`, kept out of the headers the oracle includes so a host change does not relink `ct_oracle`),
`data_revision.h` (generated by `tools/gen/data_revision.py write`: the extractor's revision stamp) and `macos.h` (the
macOS integration's interface).

The sources live in folders, and a file's folder is its layer: `tools/layer_check.py` reads it, and the core may not include
anything of the host. A header is included by its bare name; the ones of `src/sound`, `src/tables` and `src/art` by
their path from `src/`. `CMakeLists.txt` keeps one source list a folder. Three headers stay in `src/` itself, because
the generators name them by that place: `data_revision.h`, `datapack.h` and `seq_xlat.h`.

Two kinds of ROM number have a name and one place: an instruction of the game's scripts (`src/core/room/field_ops.h` for a
room's, `src/core/battle/anim_ops.h`, `fx_ops.h` and `ai_ops.h` for a fight's animations, effects and enemies) and the offset
of a table in the file (`src/assets/rom_tables.h`; the ones only a fight reads, `battle_rom.h` and `battle_internal.h`). Each
says beside the name what it does and where the cartridge keeps it.

### `src/core`: the game itself: no window, no picture, no option. What every part of it uses

| File | Role |
|---|---|
| `boot.c` | The reset path: native-mode entry and the boot register init. |
| `game_frame.c` | The frame (`game_frame.h` `CtFrame`, `g_frame`): all a picture of the game shows, as data, filled once a frame and read by the drawers and the mods. Its parts are `frame.h`'s. |
| `plain_post.c` | A sound command the game posts and has served at once: the hook the program with a sound machine sets. |
| `timing_rule.c` | Which parts of the timing rule are on: its measurement switches, read once; cycles to frames, on the CPU's clock and the beam's. |
| `load_clock.c` | The black frames the load of a room or of the world map takes: the work priced, with the sound driver's time of the posts inside it. |
| `load_lengths.c` | The list of a run's loads and the black frames of each, written out and played back: a measurement (`tools/load_frames_table.py`), nothing of the game's. |
| `vwf.c` | Bank `$C2`'s proportional-text engine (`C2/57DF`, `C2/5823`). |

### `src/core/state`: the game's state by name

A view is a struct of bytes over the game's 128 KB (`state_word.h` says how one is written). Only the function that hands a view
out knows where its bytes lie, so that a part of the state can move to storage of its own without touching who reads it.

| File | Role |
|---|---|
| `state_word.h` | The numbers of two and three bytes, and the compile-time check of a field's place. |
| `party.h` | The characters: a character's sheet (`CtCharSheet`, `ctSheet` / `ctSheetC`). |

What has no view yet is read by its name in the 128 KB, a header a mode: `field_ram.h` and `field_vm.h` (a room), `battle_ram.h` (a fight),
`world_ram.h`, `seq_ram.h` (the stages), `menu_ram.h`, and `bank7f_ram.h` for the second 64 KB, where the story's flags are. The modes share the
low page, so one byte has a name in several of them: the name to use is that of the mode that runs the line.

### `src/core/saved`: a saved moment

| File | Role |
|---|---|
| `state_file.c` | The container of a saved moment: named parts, columns by tag, one sum over the whole; a file that was cut or changed is refused, a part or column of a later program skipped. Not used by F5 yet. |
| `crc32.c` | The sum of zip and PNG files and of a saved moment. |

### `src/core/room`: a room

| File | Role |
|---|---|
| `tileanim.c` | The field's animated background tiles (`FD/DE98`, `FD/E022`). |
| `ct_vm.c` | The room's event script, live: its ops' dispatch, a visit's step, the scene made from the location's script. `ct_vm_core_priv.h` is what it shares with the files cut from it (the rows below). |
| `ct_vm_tick.c` | A tick of the room: the head's fades, the window effects, the runner's queue, the movers, the activation, the drain. |
| `ct_vm_party.c` | The lead's and the followers' step inside the script's op B0. |
| `ct_vm_ahead.c` | The next pass run ahead on a copy of the memory, for the line tables the picture already shows. |
| `ct_vm_actors.c` | The room's objects as the rest of the game sees them: asked about, placed, activated, touched. |
| `ct_vm_state.c` | The room in a saved state: written, and read back from every version. |
| `ct_vm_window.c` | The field's window effects out of `ct_vm.c`: the window wipe (ops `FF 92`-`95`), the iris (C0/21E1 entries 1-2, C3/0077's circle), the colour-window circle (4-5), the fixed circles (7-A) and the quad window (6/0E, C3/0EFA). `ct_vm_priv.h` is the private model the `ct_vm*.c` files share (`Mem`, `r8`/`w8`, `struct CtScene`). |
| `ct_vm_follow.c` | The party followers out of `ct_vm.c`: the ROM's velocity ring (C0/A26B's conga, the followers' anim arm C0/9F17, the inline follower pass). |
| `ct_vm_seed.c` | The script machine taken up from a WRAM image (`--loadwram`, a seed state), and where an object's script stands. |
| `ct_vm_camera.c` | The field camera out of `ct_vm.c`: the seek C0/91AC, the commit C0/93E1, the gate C0/99DE, the entry's camera law C0/7506 and the layers' scroll (C0/74AC's half window, the parallax decode, the published counters). |
| `ct_vm_textbox.c` | The textbox unpark out of `ct_vm.c`: the box machine's own `$0129` (C0/1F87's arms after a box opens, the reveal, the A press, the close), field_textbox_unpark.md. |
| `ct_vm_objload.c` | The OBJ palette allocator (C0/7170 / C0/734C) and the object loaders' WRAM mirrors (NPC, PC, monster; the PC slot and follower arms; the op bodies' C-field mirrors `vmObjByteOp` / `vmPlaceOp` / `vmFadeOp`) out of `ct_vm.c`. |
| `ct_vm_wram.c` | The WRAM image's life out of `ct_vm.c`: cold init (C0/000E), the location load's clears (C0/58CA), `CT_WATCH`, the `CtWram*` API and the opened-door list `$7F:1CC8`. |
| `ct_vm_mover.c` | The live VM's side of the move ops: `moveOp` runs `move.c`'s `CtVmMoverFamily` and refreshes the C mirrors; the facing byte and the call ops' scratch. |
| `ct_vm_frame.c` | The frame's services around `CtSceneTick` out of `ct_vm.c`: the box machine C0/1F87, the `$0117` bit 5 copy service (C0/1770-188B), C0/21E1's entry 0C (the warp circle's wait), obj0's slot-1 frame and the exit commit. |
| `move.c` | How a room's objects move: the step from a heading and a speed, the walls, the snap to a target. `move.h` is what the rest calls; `move_priv.h` what the files cut from it share (the rows below). |
| `room_runner.c` | Who runs in a frame and in which order, on the 128 KB alone. |
| `vm_runner.c` | The script's runner: the table of its ops, a visit, the lead and the followers inside it. |
| `vm_ops_flow.c` | The script's ops that decide what runs next: calls, jumps, tests, waits, the scheduler. |
| `vm_ops_vars.c` | The script's ops on values: the variables, the work RAM, the items, the random number, the last choice. |
| `vm_ops_move.c` | The script's ops that place, turn and move an object. |
| `vm_ops_object.c` | The script's ops on an object itself: loaded, shown, enabled, its speed and its bytes. |
| `vm_ops_anim.c` | The script's animation ops. |
| `vm_ops_party.c` | The script's ops on the party: who is in it, loaded or sent to walk. |
| `vm_ops_screen.c` | The script's ops on the picture: the text box, colours, fades, effects, the scroll, the screen's mode. |
| `vm_ops_sound.c` | The script's sound ops. |
| `vm_ops_exit.c` | The script's ops that leave the room: another one, a menu, a fight. |
| `vm_menu_calls.c` | What the script asks of the menu's bank: the sound and item calls of C1 and C2, their lists in the work RAM. |
| `obj_anim.c` | An object's animation: which one shows, its clock, the queue and the tiles' arena. |
| `obj_draw.c` | The objects' draw list and their pieces' way to the OAM. |
| `obj_load.c` | An object loaded: its record, its sheet, its palette and its tiles' slot. |
| `room_bg.c` | The room's background tilemaps: built whole, and their edges as the camera moves. |
| `room_caption.c` | The plane of the captions: its words, its uploads and its op. |
| `room_tilecopy.c` | Blocks of the map copied while the room runs (ops E4 and E5). |
| `door_chest.c` | The room's doors and chests (`C0/0D3E`): a door opened or a lid lifted in the map, their sound (`C0/1B90`), a chest's four words into VRAM (`C0/EFD6`). |
| `draw_list.c` | The field's draw list as the draw pass met it (`C0/B271`): whose each OAM entry is. A recording; the drawers read the OAM. |
| `exits.c` | The room's exits: the cell the lead stepped on (`C0/9CAB`) and the destination asked for (`C0/9CF5`). |
| `lead_collide.c` | The lead against the room: the planes of a tile (from WRAM or `CT_ASSET_COLLISION`), the tile fetch, the arrival's tile and the step through the controller `C0/881E` / `C0/8A6D` (`fieldPlayerCollide`). |
| `collision.c` | Field tile collision and z-planes. |
| `field_menu_save.c` | The room under a menu: what it puts away as one opens (`C0/011B`), how it comes back (`C0/01A5`, `C0/1A03`, `C0/286C`) and the black frames that takes. The picture's side of it is asked for through `CtFieldMenuReturn`. |
| `pad_latch.c` | The controller as the game reads it: the NMI's latch `C2/84D2`, the menu's with the repeat's rate, the one that reads no pad. |
| `player.c` | The lead's input-to-velocity controller (`C0/881E` and its helpers). |
| `objslot.c` | The palette-effect record service (`FD/E39C`), one body shared by the field and the battle. |
| `field_cost.c` | What the field's reload after a menu costs, priced from the ROM's control flow (`C0/01A5`, `C0/286C`). |
| `room_irq.c` | What the room's screen interrupt does after the picture (`C0/ECCC`; a fight's `D1/FE97`): the decision's hand, a door's block or a chest's lid, the animated tiles. Who draws the room is told through `CtRoomIrqOut`. |
| `room_map.c` | A room's map into WRAM and what stands on it: the tile packets, the image, header, cells and exit plane (`C0/A33B`), the palettes, the text window's gradient, the animated tiles, the doors already open, the object slots. |
| `lead_step.c` | The one the player walks (`CtLead`): the direction and the run off the pad (`C0/88EE`), the step and the lead's own animation (`C0/881E`, `C0/9E84`), the step a script holds and the one the floor alone makes. |
| `room_loop.c` | The ways into and out of the room's main loop: a fresh entry (`C0/286C`) and its ramp (`C0/2848`), the defeat (`C0/02A0`), the reboot's places (`C0/3B98`, `C0/3B4B`), op `0xFF`'s fade (`C0/3FBB`). |
| `room_pause.c` | Start pauses the room (`C0/18DF`). |
| `treasure.c` | The room's treasure chests: the records at `$F5:F000`, the opened bits, the chest plane and its pre-bump, the A button before a chest (`C0/1DF4`), the award's AddItem / AddGold and the `$DE:FF00` message. |
| `vram_image.c` | The room's VRAM as the port holds it, and which of its words are known: the map's, the characters, BG3's plane. |
| `window_map.c` | The text window's two tilemaps: its frame's rows (`C0/29F7`), its text's (`C0/2B78`), and their upload. |
| `wipe.c` | The window wipe `C3/01E4` with its seed `C3/02DD`, and the overworld's window object `C6/E241` / `E27E`, native. |
| `hdma_table.c` | The field's HDMA table builder `FD/C2C1`, native. |

### `src/core/battle`: the fights

| File | Role |
|---|---|
| `fight_entry.c`, `fight_return.c` | A room's side of a fight: which of its objects are the enemies (`C0/0617`) and all the fight reads of the room (`C0/024C`, `fightEntryStage`); at the end the acknowledge, who stays and where (`C0/0715`), the outcome (`C0/0283`) and the room built again (`C0/0304`, `fieldBattleResume`). |
| `fight_end.c` | The waits a fight ends with: the room's sounds put back (C0/1BE6), its reload and the five passes of the main loop it waits through (C0/0304). |
| `fight_list.c` | The fight's draw list as the compose met it (`CF/E83A`): whose each OAM entry is, by combatant, kind and place in the run. |
| `battle.c` | The battle module's main loop: an iteration, a frame, the pause, the tests' run. The rest of the module is in the `battle_*.c` files below (`battle_module.h` is what each of them sees; `battle.h` the public interface; `battle_core_priv.h` what the files cut from `battle.c` share). |
| `battle_boot.c` | A fight's boot, in the ROM's order. |
| `battle_stage.c` | Who is in a fight: the party's gear and stats, the enemies' staging, the combat's start. |
| `battle_turns.c` | Whose turn it is: the random numbers, the ATB, the ready queue, the cursor over the targets. |
| `battle_action.c` | An action from its dispatch to its tail. |
| `battle_popups.c` | The numbers over the combatants. |
| `battle_pc_pose.c` | A member's pose: the ladder of its windows and its tiles' upload. |
| `battle_messages.c` | The boxes of a name and of a command's message. |
| `battle_death.c` | Who died: the sweep of the dead flags and what it stages. |
| `battle_nmi.c` | A fight's interrupt: the uploads, the effects' palettes and loads, the OAM as shipped, the strip. |
| `battle_exit.c` | A fight's end: fleeing, defeat, the last forms and the module's tail. |
| `battle_art.c` | A fight's art read from the ROM and the staged memory: sheets, poses, cells, palettes, the status icon. |
| `battle_sound.c` | The sounds a fight posts. |
| `battle_trace.c` | What a fight prints for the checks (CT_BATTLE_TRACE). |
| `battle_effects.c` | The effects of a fight around their program: the sprites' sheets and frames, the load, the palettes, the screen shake, the per-line scroll records. `battle_effects.h` is what `battle.c` calls; `battle_fx_priv.h` what the four files share. |
| `battle_fx_ops.c` | The effect program (bank CD): what each of its instructions does, and the backgrounds it swaps. |
| `battle_fx_shapes.c` | The shapes an effect cuts out of the screen: lines, triangles, quads, half planes and circles, into the two windows' line buffers. |
| `battle_fx_lines.c` | A fight's picture as registers a line (`frame.h` `CtFrameFight`): the HDMA tables walked once a picture, the line cuts, and how the shapes go on past the screen (a mod). |
| `battle_move.c` | The enemies' movement on the battlefield: the mode machine C1/3714 and its classes, the arrival, the facing toward a target. `battle_move.h` is what the module's other files call. |
| `battle_formula.c` | What an action does to its targets: the software multiply and divide (C1/C90B, C1/C92A), the 12-byte attack header, the damage formulas' shared stages (C1/E0F5), a tech's effects and its executor (C1/D523), the counters and the death dissolve's steps. `battle_formula.h` is what the module's other files call. |
| `battle_fxpic.c`, `battle_fxscatter.c`, `battle_fxwide.c` | A battle effect past the game's own screen (mods: the widescreen, the taller picture; the game reads none of it): its picture on BG3, the figures it scatters, the circles of its windows. |
| `battle_hud.c` | The HUD strip of a fight: the band animator CD/05B2, the frame rows at `$7E:0B40`, the status-icon machine, the run-away counter, the selection bracket's clocks, the strip's WRAM images and the message window. `battle_hud.h` is what the module's other files call. |
| `battle_script.c` | The fight's action scripts (C1/4CA2): armed, their tracks walked an op at a time, a frame of them. |
| `battle_script_ops.c` | The fight script's instruction set, by family. |
| `battle_script_place.c` | Where a script's combatants are: their feet, the points an operand names, the facing, the slides and hops. |
| `battle_script_movers.c` | The movers the script arms and the frame service runs: the orbits, the arcs, the homing move. |
| `battle_script_anim.c` | What a script animates: the combatants' poses, the trail, the flash, the effect objects, the palettes' cycles. |
| `battle_command.c` | The player's command in a fight: the target select and its commit C1/1626, the Tech and Item menus, the pad latch CD/0340 and the menu pass C1/1153. |
| `battle_status.c` | The timer machine C1/8120-8345: the staging C1/FCFE, the status timers and their handlers C1/B92D, Lifeline, and the turn a disabled PC loses (C1/883D, FD/AB30). |
| `battle_victory.c` | What a won fight pays: the level-up C1/F623, the tech pass C1/F205, the drops, the rewards and the results message machine CD/01B3. |
| `battle_timing.c` | The action-timing layer of the anim scripts: an opcode's length and class from its handler, the parse, and an action's span. |
| `battle_walk.c` | The idle walk of a fight: the PC group's and the enemies' roster walk C1/2DA9, the pose gather C1/1C4A, and the walk's seeds and probes. |
| `battle_pc.c` | A PC's physical: the walk to the target, the bank-CE engage choreography on mvLive, and the linear slide every move op shares (C1/6299, CF/F113). |
| `battle_ai.c` | The enemy AI interpreter (CC/8B08's scripts: conditions, the action cursor, targeting and its redirects, the counter turn). `battle_ai.h` is what `battle.c` calls; `battle_internal.h` is what the module's files use of `battle.c`; `battle_rom.h` holds the offsets of the ROM tables the module reads. |

### `src/core/menu`: the menus and the save file

| File | Role |
|---|---|
| `menu.c` | The ROM's names, texts and window lists the screens read, and the Item screen's frame part. `menu_priv.h` declares what the `menu*.c` files share. |
| `menu_use.c` | What using an item or a tech from the menu does: whom it may reach, what it restores, what it costs. |
| `menu_bag.c` | The bag and what the party wears: the inventory's order, the gear a member may take, the sheets worked out again. |
| `menu_sprites.c` | The party's figures on the menus: which pose each is asked for, loading and showing. |
| `menu_atbsel.c` | A new game's question, Active or Wait: its text and cursor. |
| `menu_input.c`, `menu_equip_input.c`, `menu_item_input.c`, `menu_tech_input.c`, `menu_save_input.c`, `menu_loader_input.c` | What the buttons do in the menus: the ribbon and every screen's cursor, then the larger screens one a file. They move the open menu (`CtMenuSession`, `menu_session.h`) and ask the program around them for the battery through `CtMenuInput`. |
| `menu_run.c` | How a menu opens, goes on and closes: the frames before its first picture (S0, P) and what each builds, what runs in every frame whatever the screen, the party's figures, the end of the visit. |
| `menu_sfx.c` | The menus' sounds: the stager `C2/EB03` and its throttle, the open's five commands `C2/8096`, the naming screen's and the in-game menu's posts; the scrollbar seeds and the string slot that go with them. |
| `menu_shop.c` | The shop (menu mode 2, screen `$0C`): buy, sell, the quantity windows and the equip sub-mode, and the fill of its frame part (`CtMenuShopFill`). |
| `menu_panel_poses.c` | The members' poses in the panels of the Item and the Tech screens (weak below a part of the HP). |
| `menu_load.c` | The load screen (menu mode 0, screen `$0E`): the cursor and its graph, and the fill of its frame part (`CtMenuLoaderFill`). |
| `menu_config.c` | The Config screen (menu screen 4): its toggle machine, and the fill of its frame part (`CtMenuConfigFill`). |
| `save_repair.c` | What a save lost to the no-ROM defects of 0.25.0-0.37.0, put back as a slot is loaded (docs/DECISIONS.md, 2026-12-24); the copy of the file kept before it is written. |
| `menu_save.c` | The save screen's write and checksum, the slot gate and load (`FF/F9C4`, `FF/FAA3`), the new-game wipes (C2/95BB, C2/956E) and the boot SRAM scan (C2/8D6A), moved out of `menu_save.c` unchanged; and the fill of the Save screen's frame part (`CtMenuSaveFill`). |
| `menu_tech.c` | The Tech screen (menu screen 3): the tech lists and their costs, and `CtMenuTechFill`, which describes the screen as a frame part (`CtFrameTechMenu`). |
| `menu_tilebuf.c` | The menu's tilemap buffers (`$7E:3E00-$5DFF`): the writers of `C2` the port follows (window programs, tabs, equip and list screens), the four records into VRAM and their drain `C2/8663`. |
| `menu_form.c` | The Form screen (menu screen 5, C2/C621) and the exchange with reserves (screen 7, C2/C7A6): their rosters and cursor, and the fills of their frame parts (`CtMenuFormFill`, `CtMenuExchFill`). |
| `menu_equip.c` | The Equip/Status screen (menu screen 1) as a frame part: `CtMenuEquipFill` fills `CtFrameEquipMenu` from the WRAM image and a `CtMenuEquipState` (the gear slots, the candidate list and its preview, the entry slide and way back C2/A71E, C2/A7B7, C2/A85C). |
| `menu_cost.c` | What the menu's open costs, priced instruction by instruction. |

### `src/core/world`: the world map

| File | Role |
|---|---|
| `world.c` | The overworld: camera and scroll engine (bank `$C2`), mover, tilemap streaming, the ambient-object VM, party followers. |
| `world_cost.c` | The CPU cost of bank `$C2`'s NMI-off stretches: the rebuild after a screen of its own, the way back from a menu, the map's packets. |
| `world_lead.c` | The lead's visit in the object pass (`C2/3404`): the pad on a cell, the step, the entrance. |
| `world_load.c` | A world's load: its data into WRAM and VRAM, the party's sprites, the entry and its song, and the rebuild after a menu, the gauge or the map (`C2/2C93`). |
| `world_run.c` | How the world map runs (`CtWorldRun`): its main loop's waits, the screens of its own -- the time gauge (`C2/261D`) and the map of the world (`C2/258D`) --, the memory a screen borrows, the end of the object pass, and the way out, to a location or another world. |
| `world_epoch.c` | The Epoch on the overworld map (classes `$309E`, `$42DD`, `$495E` and the lead's modules 2/4/5), moved out of `world.c` unchanged; `world_epoch.h` declares what the two files share. |
| `world_dactyl.c` | Vehicle B, the Dactyls (loc 1F3): the ride, its mate and their shadows, moved out of `world.c` unchanged. |
| `world_map.c` | The world map (`$027C` = 6, C2/631F), the time gauge (`$027C` = 8, C2/6A34) and the rest of the file's tail (the ambient-object frame, the stream apply), moved out of `world.c` unchanged. |
| `world_vehicle.c` | Boarding and leaving a vehicle (`$027E` 4 / 5), the native object addresses behind them and the iris hook, moved out of `world.c` unchanged. |

### `src/core/stages`: the sequence stages and the title

| File | Role |
|---|---|
| `title_intro.c` | The title sequence as the overlay's own machine (the `$C3` script interpreter and its NMI hooks), not a recording; the credits run on it too. What it shows is a frame part, `CtFrameTitle` (`frame.h`). |
| `title_figs.c` | The figures the title's sprites are, by name: each one's package and the sprites it gives. The machine draws them into the OAM, the drawer reads them. |
| `seq_stage.c`, `seq_stagelib.c` | The `$C3` stage machine every sequence stage shares (declared in `seq_race.h`): the script interpreter `C3/0AFF`, the overlay and common init, the stage NMI and its song check, the fades, the curtain `C3/01E4`; and the overlay's routines several entries call (the RNG `C3/02DD`, the stars, the mode-7 matrix). |
| `seq_race.c`, `seq_ending.c`, `seq_entry3.c` ... `seq_entry7.c`, `seq_entry13.c` | The `$C3` sequence stages, native: the motorcycle race, the ending, and entries 3, 4, 5, 6, 7 and 13, each one's setup and tasks on that machine. |
| `seq_screen.c` | The stages' screen: the registers, memories and line records their code fills. No pixel is drawn here. |
| `seq_racepic.c`, `seq_endingpic.c`, `seq_entry*pic.c` | What each of those stages puts on that screen. |
| `seq_gwarp.c` | The gate warp (bank `$FD`, ops `FF 80`-`8F`), native: logic and picture. |

### `src/assets`: the player's data

| File | Role |
|---|---|
| `rom_verify.c` | SHA-1 check of the supported dump; strips a copier header. |
| `assets.c` | Loader for `ct_assets.dat`. |
| `lz.c` | The game's LZ decompressor (the format reverse-engineered by Michael Springer, via CTViewer), graded on its output. |
| `romview.c`, `rom_census.c` | ROM-free reads: each ROM read served from `ct_assets.dat`'s tables, and `CT_ROM_CENSUS`, which records which code reads which ROM page. |
| `datapack.c` | The data-free build's loader of the table pack (inside `ct_assets.dat`, or `ct_tables.dat`; [ROM.md](ROM.md#the-data-free-belthasar)). |
| `ct_need.h` (in `assets.c`) | `CtNeed` / `CtNeedZero`: the memory a room, a fight or a decompression cannot do without. Refused, it calls the host (`fieldStop`: the report, a message, exit code 5); it never returns NULL. `CtSpare`: what the game goes on without; it may. |

### `src/render`: the pictures

| File | Role |
|---|---|
| `fight_fx.c` | An effect's layer over the arena: BG3 through the two windows and the colour math, from the lines `battle_fx_lines.c` hands over; in a pack's art too (a mod). |
| `menu_draw.c` | What every menu screen is drawn with: the windows, the text and numbers, the icons, the party's panels and figures. |
| `scene.c` | Field-scene rendering: one load path (ROM or `ct_assets.dat`) feeding one compose path (layers, priorities, colour math). |
| `oam.c` | Field sprite assembly into OAM (`C0/B276` onward), checked byte for byte against the oracle. |
| `map_layers.c` | a pixel of the field's map worked out from its layers (the rules of scene.c's bake, one pixel at a time); checked against the canvas by CT_LAYERCHECK; draws what window 1 shows, the split arena rows and a fight's layer alone |
| `map_verify.c` | CT_MAPVERIFY: what a bake left of the map as it was, against the same drawn from nothing |
| `tile_ids.c` | Which picture of the ROM each character of the field's map is (a packet and a place in it): from the load's list and from the animated tiles' DMAs. `tile_ids_check.c` is `CT_TILECHECK`, which reads the art again by the ids. |
| `sheet.c` | A sprite sheet's frames as the ROM packs them: a unit's pixels, a frame's box and its units' places in it. |
| `world_pic.c` | The overworld's drawers: the map's view (BG1-BG3, the OBJ layer, window 1, the colour math), the time gauge, the world map and the frames between. They read the frame's parts (`frame.h`) alone: no `World`, no WRAM, no VRAM. |
| `host_text.c` | The text the Belthasar program draws: the dialogue font and its glyphs, the field's text box and its window, the decision box and the menu font. `host_text.h` is its interface. |
| `battle_draw.c` | What a fight shows that is no figure, drawn over the host's composed frame: the HUD strip, the message window, the results box, the run-off's mosaic. `battle_draw.h` is what the host calls; `field_canvas.h` is what a drawer in its own file uses from the host's compositor (the plot, the per-pixel records, the field's VRAM image). |
| `fight_figures.c` / `.h` | The fight's figures as a list, made before the painting (`fieldFightFill`): the recorder, the ROM's OAM order, each combatant's turn in it, the bracket, the hand. `fight_members.c` (the stance, the pose engine, the status icon), `fight_enemies.c` (an enemy's cells, its trail) and `fight_sprites_fx.c` (the numbers, an effect's objects and cloud, the dissolve) add the pieces. A mod reads this list, not the battle's memory. |
| `fight_obj_vram.c` | The OBJ characters of a fight over the field's VRAM: each combatant's upload, and which sheet of an effect each tile came from. |
| `fight_pose_checks.c` | The pose engines against the cartridge's own cells (two self-checks). |
| `battle_oam.c` | The fight's OAM as the ROM builds it each frame (`CE/F066`, `CF/E83A`), from the state kept at the compose; the picture takes the sprites' tiles and colours from it. |
| `battle_pieces.c` | The fight's sprite pieces drawn: one piece per OAM entry, listed by `fight_figures.c`. |
| `menu_shop_pic.c` | The shop's drawer: it reads `CtFrameShop` (`frame.h`) alone, no WRAM. That part borrows the shop's two tilemaps for the frame. |
| `menu_save_pic.c` | The drawer of the save and load screens and the overwrite prompt: it reads `CtFrameSaveMenu` (`frame.h`) alone, no WRAM or SRAM. |
| `menu_tech_pic.c` | The Tech screen's drawer: reads that part alone, no WRAM. |
| `menu_form_pic.c` | The drawers of the Form screen (its ribbon preview too) and of the exchange, windows included: they read `CtFrameFormMenu` / `CtFrameExchMenu` (`frame.h`) alone. The exchange's part borrows the wave's and the prompt's tile buffers for the frame. |
| `menu_equip_pic.c` | The drawer of that part, `CtMenuDrawEquip`: no WRAM. Also the shared pieces of the party's column (the hand, the ATK/DEF row, the text layer the slides move). |
| `menu_pic.c` | The menus' drawers that read a frame part alone (`frame.h`), no WRAM: the Item screen (filled by `menu.c` `CtMenuItemFill`) and the lists' scroll bar. |
| `menu_config_pic.c` | The drawers of the Config screen (filled by `menu_config.c` `CtMenuConfigFill`) and of the battle-mode selector (`menu_atbsel.c` `CtMenuAtbSelFill`), from their frame parts alone, no WRAM. |
| `menu_name_pic.c` | The naming screen's drawer: it reads `CtFrameNaming` (`frame.h`, filled by `field_menu.c`) alone, no WRAM. |
| `title_pic.c` | The drawer of the title and the credits: reads that part alone, nothing of the machine. |
| `obj_limits.c` | The switch of the PPU's sprite limits of a line (a mod turns them off). |
| `seq_pic.c` | The drawing of that screen, and its frames between. |

### `src/audio`: the sound

| File | Role |
|---|---|
| `audio.c` | The sound system: the bank `$C7` driver upload, the song loader and the command channel. It drives the sound machine in C (`sound/`); `CT_AUDIO_SPC=ref` runs the vendored SPC700/DSP instead, in a program that has it. |
| `c7_clock.c` | The time a call to the driver's code takes: the CPU's side by the instruction, the beam and what it steals, the sound processor level with both at every access to its ports. |
| `audio_inside.h` | The sound's own state (`struct CtAudio`), for the files that are the sound. |
| `effect_takes.c` | Each of the game's sound effects played alone, from its first sample to its last, for who writes them out. |
| `song_takes.c` | One of the game's songs played alone, to its end or to where it goes round, for who writes them out. |
| `sound/*.c` | The sound processor in C: `driver.c` (the SPC700 program, routine by routine), `machine.c` (its clock, timers, ports and S-DSP), `mixer.c` (the S-DSP, sample-exact against `snes/dsp.c`), `timing.c` (the cost table's asset), `coro.c`; `keep_music.c`, a mod: the song on a machine of its own, so that a sound effect takes no voice from it; `reference.h`, the vendored core behind it where the program has one. |

### `src/mods`: the player's options that go past the cartridge

| File | Role |
|---|---|
| `title_intro_mods.c` | The title sequence's picture at the host's options (wider, sharper, frames between: `CtTitleIntroRenderEx`). A mod, outside the ROM mandate; compiled as part of `title_pic.c`, whose static compositor it draws with. |
| `motion.c` | Mods: what each pixel of the picture moves with (its owner), and the redraw at a higher internal scale or between two frames. |
| `hdraster.c` | Mods: a field figure drawn from other art than its tiles, on the enlarged picture: the player's art pack or one of three test sources, what shows at each pixel, the frame without those figures for the frames between, the census (docs/DECOUPLING_PLAN.md, P6). |
| `artfile.c` | Mods: the files of a pack's folder: the one place that opens, lists and writes them. |
| `artpack.c` | Mods: the art packs, folders of pictures shown in place of the game's own: the packs there are, the pictures of the one that is on, and the export of the game's art as a pack ([ART_PACKS.md](ART_PACKS.md)). |
| `oggfile.c` | Mods: a pack's OGG song, read as it plays by xiph.org's decoder (`vorbis/minivorbis.h`, unmodified; this is the only file that sees it), whose memory, stack and reading it bounds. |
| `soundpack.c` | Mods: a pack's songs and sound effects, WAV files and OGG songs heard in place of the game's own: found, read as they play and brought to the sound processor's rate ([ART_PACKS.md](ART_PACKS.md)). |
| `effects_export.c` | Mods: the game's own sound effects written out as a pack's. |
| `songs_export.c` | Mods: the game's own songs written out as a pack's, in steps, so that the window goes on meanwhile. |
| `sounds_where.c` | Mods: the lists of where the game plays each song and each effect outside the fights. |
| `wavfile.c` | Mods: the WAV files the exports write, with their loop. |
| `textpack.c` | Mods: a pack's texts: the files read, the dialogue drawn in the game's boxes in place of its own, the game's written out. |
| `wordpack.c` | Mods: a pack's words for the menus, the fights and the maps: the game's lists of them, the entry that stands for each, and the menu about to be drawn with them in it ([ART_PACKS.md](ART_PACKS.md)). |
| `fightwords.c` | Mods: a pack's words in a fight, in the picture's copies of the strip and of the message window. |
| `mapwords.c` | Mods: a pack's names of places on the overworld and the label of its map, in the picture's copy of the sprites. |
| `artmap.c` | Mods: the art packs' part for the scenery: a sheet a graphics packet, read, checked and exported, with the lists of the locations and palette rows that use each ([ART_PACKS.md](ART_PACKS.md)). |
| `arttech.c` | Mods: the art packs' part for the techs: the sheets of sprites their effects load and those of their backgrounds, read, checked and exported, with the list of the techs, items, weapons and attacks that load each ([ART_PACKS.md](ART_PACKS.md)). |
| `packzip.c` | Mods: a pack installed from a .zip, for the options and `--pack-install`: the archive read and judged whole before a file is written, and a bad one undone. |
| `maphd.c` | Mods: the scenery of an art pack on the enlarged picture, where the frame still shows the map; the layers' rows for the frames between. |
| `png.c` | The art packs' pictures: PNG files read, those of up to 16 colours written, with no library. |
| `fieldnative.c` | Mods: the field's frames between drawn natively from the map's layers and the sprites' own pixels. |
| `widext.c` | Mods: the loader of `ct_wide.dat`, the Steam release's widescreen margins, read from the player's own copy by `tools/steam_wide.py` ([WIDESCREEN.md](WIDESCREEN.md)). |
| `scene_art.c`, `art/entry3_sides.h` | Mods: the scene adjustments' new art for the special scenes; `art/entry3_sides.h` is generated by `tools/scene_art_entry3.py` and holds no ROM pixel ([WIDESCREEN.md](WIDESCREEN.md)). |

### `src/platform`: the window, the files, each system

| File | Role |
|---|---|
| `launcher.c`, `launcher_ui.cpp`, `launcher_ui_stub.c` | The player's first start: the ROM screen that runs the setup (Windows and Linux). |
| `macos_paths.m`, `macos_window.m`, `macos_menu.m` | macOS only (`macos.h`): the bundle's data folder and writable Application Support paths, the window's aspect constraint, the app menu's Settings item (it opens the F1 overlay). |
| `android.c`, `touchpad.c` | The Android host, with what its file screen asks of the game (the files' checks, a pack's .zip); the on-screen gamepad. |
| `nx.c`, `crash_report_nx.c` | The Switch host, and its stand-in for `crash_report.c` ([SWITCH.md](SWITCH.md)). |
| `player_files.c` | Which of the player's files the Android app runs on, and why not: asked by its start and by its file screen. |
| `settings.c` | `ct_settings.ini`: the player's options. Headless runs never read it. |
| `omp_policy.c` | gcc builds only (`CT_OPENMP`): parks the option pictures' OpenMP threads between pictures (issue #6). |
| `crash_report.c` | The player's crash report (host only): on a fault, `ct_crash.txt` (the fault, the frame, the location, the mode), a snapshot through `fieldCrashSave` and, on Windows, a minidump. `CtCrashStop` writes the same file when the game must stop with no fault (`fieldStop`, field.c: no memory left, a location that is not in the data). |
| `debug_sections.c` | A debugging aid: the program's writable sections to a file, to diff two runs' globals (Windows only). |
| `overlay.cpp` | The F1 options overlay (Dear ImGui) over the paused game. |
| `overlay_stub.c` | The no-overlay build, used when `third_party/imgui` is absent. |
| `present.c` | The presenter: the window and its backend behind one interface; the SDL_Renderer and OpenGL 3.3 backends. |
| `present_vk.c` | The Vulkan backend (headers only; the driver's loader is reached through SDL at run time). |

### `src/app`: the game's main loop around the core

| File | Role |
|---|---|
| `field.c` | `Belthasar.exe`: `main()`. The start in three parts (the platform, the game, the player's window and sound), then the frame loop, which reads as the frame's order: each line is a phase (`frame_phases.h`) over the run's state (`FieldMain`). Also the crash report's snapshot and the stop when the game cannot go on. |
| `frame_input.c` | The frame's first phases: the window's events, the options, the pad, the menus asked for, a menu on screen, and who runs this frame. |
| `frame_room.c` | The room's logic phases: the text box, what a script asked for, the head of the main loop, the lead, the script machine, the ways out, the tile copies. |
| `frame_picture.c` | The room's picture phases: the screen's registers, the camera, the map, the figures, what stands over them, a stage's picture. |
| `frame_probes.c` | What a test asks of a frame by environment variables: shots, memory dumps, traces, pokes. Nothing in it runs in a player's game. |
| `host_pace.c` | The host's clock: one engine frame each 1/60 s for the picture and the sound, and the screen's refresh as that clock (a mod). |
| `host_screen.c` | The window's side of the picture: its size and place, the notices over it, the upload at the options' scale. |
| `host_present.c` | A frame shown: the picture, the pictures between two frames (a mod), the checks that redraw them, F5's pictures. |
| `picture_shared.c` | What the picture's drawers share: the pictures of the frame being composed, a point plotted, the sprite cells within the line limits, a tile's front half. |
| `field_modes.c` | `Belthasar`'s headless test modes that run field-side logic without a window (`--menucost` ... `--itemtest`), moved out of `field.c` unchanged. |
| `field_window.c` | The field's windows as the compositor reads them: the iris window (window 1 on BG1/BG2 and on BG3 from HDMA channel 5's table, C0/21E1's circles) the colour window (window 1 as the colour math's, C0/2409) and the text box's HDMA rows (channels 4 and 6), moved out of `field.c` unchanged. |
| `field_caption.c` | The caption plane: BG3 drawn from the VRAM image the endings' staff roll and the captions write through WRAM (`fieldVramSink`, `fieldBg3PlaneRow`), moved out of `field.c` unchanged. |
| `field_winrom.c` | The field window's picture from the ROM: its tiles in the saved colour (C0/6E5C) on the map rows of `src/core/room/window_map.c` (`fieldWindowFromRom`). |
| `field_collide.c` | The field's collision: the host's `Field` (the room that is open: its picture, its planes, its bounds) and the walk scripts' dump frame. The rules are `src/core/room/lead_collide.c`'s. |
| `field_wide.c` | The field's picture past the game's view (the widescreen and the taller picture, mods): the map's wrap (`fieldBaseAt`), the wide view's mask and place, the hidden layers, the Steam data's art past a room's edge, the still layers, the BG3 row scroll and `fieldPastEdge`, moved out of `field.c` unchanged. |
| `field_wide_scenes.c` | The widescreen's adjustments scene by scene (a mod): a table of the objects a script places, shows or hides beside the 256 view, and where their picture stands meanwhile; and the objects whose own loop recolours them at every pass. It reads the scene and writes nothing to it (disasm/notes/wide_side_scenes.md). |
| `field_wide_rooms.c` | The rooms of a map that a larger picture leaves out (a mod): their rectangles, written by `tools/wide_rooms.py`, and which the view is in. |
| `field_wide_crowd.c` | The second picture of a crowd the Steam margins hold still (a mod, with the scene adjustments): a table of heads by location, each lowered a pixel or two with the room's animated-tile record it follows. |
| `field_tall.c` | The field's extra lines and the widescreen's sides (mods): which pictures get the taller picture's bands, their rows from the map, the world and the stages, the boxes and sprites past the view (`fieldTallRows`), and `fieldWideSides`, moved out of `field.c` unchanged. |
| `field_tilecopy.c` | The room's picture following the tilemap uploads: the tile DMAs (a fight's held a frame), the streamed windows, the tile-copy drain, and the screen interrupt's changes (`fieldPicIrq`, over `room_irq.c`). |
| `field_load.c` | The field's location load (`fieldLoad`), the $7E lifetime probe and the debug captures that sat with them. |
| `field_battle.c` | The host's side of a fight: it takes the room's request (`fieldBattleConsumer`, over `fight_entry.c`) and runs a headless one, with the CT_BATTLESHOT_AT / _ON shot. |
| `field_pad.c` | The field host's controller: the pad word (LakeSnes serial order), the keyboard, controller and touch screen as a pad under the player's bindings and the lockstep's input word (the pad latch is `src/core/room/pad_latch.c`'s), moved out of `field.c` unchanged. |
| `field_snapshot.c` | The player's snapshot, F5 and F9: the scene's state file and the field's VRAM image. |
| `field_lock.h`, `no_reference.c` | What the game calls of the emulator beside it (`src/verify/field_lockstep.c`), and the released program's answer: there is none. `no_reference.c` is the same for the sound's reference (`src/sound/reference.h`). |
| `field_menu.c` | The X menu's phase 2 in the field host: the mode-1 shell frame and the open screen's draw (the input is `src/core/menu/menu_input.c`'s, the frame's own steps `menu_run.c`'s); `field_main.h` holds `FieldMain`, main()'s state, which they take. |
| `field_setup.c` | field.c main()'s setup: the option loop (`fieldParseArgs`), the asset and ROM-table reads, the seeds, the story flags, the audio and the window, the frame loop's starting state (`fieldStateInit`) and the probe modes, moved out of `field.c` unchanged. |
| `field_tests.c` | field.c main()'s frame-loop blocks for the test drives: the --battletest end, the --menutest frame, the sprite test, the WRAM render and the overworld bootstrap, moved out of `field.c` unchanged. |
| `field_menuloop.c` | field.c main()'s frame-loop blocks around the X menu: its sound count, the walk script, the pictures and the sound waits of the menu's open and close (their rules are `src/core/menu/menu_run.c`'s and `src/core/room/field_menu_save.c`'s), a pending outcome; main()'s macros they use and the save block `mSave` are in `field_main.h`. |
| `field_worldloop.c` | field.c main()'s world branch: the frame on the overworld (`fieldWorldFrame`) and its pass (`fieldWorldPassFrame`), moved out of `field.c` unchanged. |
| `field_audioloop.c` | field.c main()'s frame-loop block for the sound (`fieldAudioFrame`): the frame's SPC slice and the sound posts and pacing around it, moved out of `field.c` unchanged. |
| `field_bcompose.c` | field.c main()'s frame-loop block that draws a fight's picture (`fieldBattleCompose`): the arena, the combatants, the effects, the HUD and the boxes, moved out of `field.c` unchanged. |
| `field_frameloop.c` | More of field.c main()'s frame-loop blocks: a fight's frame and its layers' drift, the text reveal, the picture, the gate warp, the play script, the debug keys, the selftest's end and a $C3 stage's frame (`fieldSeqFrame`), moved out of `field.c` unchanged. |
| `field_flow.c` | field.c main()'s frame-loop blocks for the field's flow: the X press that opens the menu, a text box's open, the wide latch, a resume's end, the door, when the lead may move, the transfer consumer, the fades, a $C3 sequence's steps and the menu phase, moved out of `field.c` unchanged; the loads' and the title's SPC leads are in `field_flow.h`. |
| `field_nmi.c` | The last of field.c main()'s frame-loop blocks: the sprites' order and gather, a location change, the event poll, the decision and walk pipe frames, and the fight's and the field's NMI frames, moved out of `field.c` unchanged. |
| `field_sound.c` | field.c's sound hooks: the location song's post (C0/1B53), the field's and a fight's sound posts and their SPC time, the cold init, the load's sound sink, the CT_LITTAPE / CT_CLKTAPE tapes, the race's sound hooks and a native stage's opening priced whole, moved out of `field.c` unchanged. |
| `field_scene.c` | field.c's scene state helpers: a $C3 stage's picture and its wide/tall begin and end, the VRAM image's seed, its step as a menu opens and its dumps, the gate warp's buffers, the entry's tilemap fill and a fight's sound posts, moved out of `field.c` unchanged. |
| `field_state.c` | field.c's process state and small host helpers: the process-lifetime $7E image, the cart's SRAM, a scene's free, the title sequence's sound mailbox, the X-menu resume snapshot, the loader's menu host, the window wipe's per-line window 2 and the wide picture's assembly, moved out of `field.c` unchanged. |
| `field_frames.c` | field.c main()'s small frame-loop blocks: the lockstep oracle's frame, a talk, the arena's apart and scroll, the animation tick, the frame legs, a stage's title, the state round trip, a cold reset, the BG windows and BG3 plane, the load's posts, the loader, the choice box, the fight's HUD, the battle test's shot and a stage end's reboot, moved out of `field.c` unchanged; the shared reboot macro `FIELD_REBOOT_PEND` is in `field_main.h`. |
| `field_sprite.c` | The field's sprites: the sprite-animation player (`animTickActor`), the sprite pixel plot with priority halves, window clip and stencil (`spritePixels`, `drawSprite`), the boot OBJ sheet and the OAM pass (`fieldOamDraw`), moved out of `field.c` unchanged. |
| `field_fill.c` | The field's frame parts (`frame.h`), filled in one place after the frame's logic and before its first pixel. |
| `field_bpieces_oam.c`, `field_bpieces_cmp.c` | The fight's sprite pieces take their tiles and colours from the OAM the NMI shipped; the second is a check, not the picture. |
| `battle_hd.c` | Which of a fight's figures and of its effects' sprites take other art on the enlarged picture, and where they show. |
| `field_hd.c` | Which of the field's figures take other art on the enlarged picture (every piece has to show what its ids name), those of the widescreen's sides and of the display's extra lines included, and where each sprite shows. The drawing is `hdraster.c`'s. |
| `field_maphd.c` | The frame's map composed again at an art pack's scale, by the frame's own steps: the field, a fight's arena, the background of the effect over it, the extra lines (a mod). |
| `host_clock.c` | What of the cartridge's timing this run keeps: whether the sound processor stands for the console's, whether its time costs frames, the free sync and instant uploads options. |
| `host_world.c` | The overworld in the Belthasar program: the frame's parts its picture is drawn from and its sound calls. The overworld engine itself is `world.c`, its load `world_load.c`; `host_world.h` is what `field.c` calls, `field_host.h` what the host's parts use of `field.c`. |

### `src/verify`: the oracle harness and the development tools

| File | Role |
|---|---|
| `main.c` | `ct.exe`: the oracle harness. Now only `main()`: the mode dispatch over `MainArgs`; every mode family moved out of it unchanged to the files below (docs/ROADMAP.md D8). |
| `harness_sweep_field.c`, `harness_sweep_battle.c` | The micro-execution sweeps (`--sweep*`): the field engine's; the overworld's and the battle's. |
| `harness_sweep_act.c` | `--sweepact` (the activate invoke's four guards, C0/5AC5), `--sweepops` (the field VM's opcodes) and `--sweepbits` (ops 63-66 with no dump), moved out of `harness_sweep_field.c` unchanged. |
| `harness_sweep_scripts.c` | `--sweepbits` with `CT_SWEEPSCRIPTS=<directory>`: every instruction of the field scripts, with the dump and with no dump (`tools/sweep_scripts.py`). |
| `harness_sweep_battle_ai.c` | The battle logic sweeps (`--sweepaitarget`, `--sweepaieval`, `--sweeptechpass`, `--sweepmoveclass`, `--sweephitroll`, `--sweepstatfetch`, `--sweeprevalidate`, `--sweeprng`, `--sweepredirect`, `--sweepmuldiv`, `--sweepdeadflag`, `--sweepdeadflagpc`), moved out of `harness_sweep_battle.c` unchanged. |
| `harness_seq.c` | The sequence stages' harness (the native stages and the translations against the oracle). |
| `harness_ow.c` | The overworld's probes and checks (`--owwatch` ... `--owprobe`). |
| `harness_fieldcheck.c` | The field's player, collision and mover checks (`--checkjoy` ... `--checksort`), frame by frame against the oracle. |
| `harness_probe.c` | The agent-facing oracle probes (`--read`, `--monitor`, `--followscene`, `--followvm`, `--teleport`, `--lifetrace`, `--callrom`, `--loadcost`) and their WRAM watch helpers. Linked into `ct_oracle` too, which dispatches `--peek` / `--monitor`. |
| `main_args.c` | `ct.exe`'s command line: `MainArgs` (main()'s options and the modes they select) and its parser `mainParseArgs`; a mode that runs during the parse returns its exit code, `MAIN_ARGS_GO` goes on to main()'s dispatch. |
| `harness_audio.c` | The sound harness: `--audiotest` (the port's driver upload against the oracle's), `--songdirs`, `--songload`, the mixer and driver fuzzers and replays, `--sndassets` and `--sndtiming`. |
| `harness_portrun.c` | The port-run harness: the early field-sprite-engine checks that run the port next to the oracle (`--checkstage1`, `--checkprio`, `--checkstep`, `--porttick`, `--portrun`, `--hookpc`, `--verifyframe`). |
| `harness_serve.c` | The oracle server and probes the slim oracle dispatches: `--serve`, `--peek` (with `PEEK_APUTRACE`, the sound handshake seen from both processors) and `--hdma`. Linked into `ct` and `ct_oracle`. |
| `harness_assets.c` | The packed field's demo and checks and the asset modes: `--datfield`, `--field`, `--scene`, `--datverify`, `--textdump`, `--lztest`, `--sheetcheck`, and (`ct` only) `--lzpack`, `--animoplen`, `--lzassets`, `--tabassets`. |
| `harness_dumps.c` | The oracle's dumps and state modes: `--dumpcgram` (and its sequence), the ARAM dump, `--dumpfb`, `--dumpvram`, `--dumpflags`, `--playflags`, `--savestate`, `--loadstate`, the WRAM dump, `ctFindLeadSlot` and `ctLoadStateOracle`; `ct` only: `--portcheck`, `--bootcheck`, `--checkoam`, `--dumpoam`, `--findoam`. Linked into `ct` and `ct_oracle`. |
| `harness_census.c` | `--loadcensus` (every CPU write of a location load, reconciled against before/after WRAM images) and `--shadow` (the port's shadow run against the oracle). `ct` only. |
| `harness_vm.c` | `--assetinfo` (a ct_assets.dat's directory), `--vm` and `--vmdemo` (the field VM from the packed assets) and `--vmdiff` (the VM in lockstep with the oracle, first divergence). `ct` only. |
| `harness_drive.c` | Timed pad scripts that drive the oracle from power-on (for example, to Crono's bedroom). |
| `ct_cpu_infra.c` | The comparison core: loads the ROM into the oracle (`CtOracleCreate`), snapshots, verification, micro-execution of single routines. |
| `ct_lake_state.c` | The `CTLS` savestate container (magic, length, CRC-32) around LakeSnes's state stream. |
| `ct_vm_bridge.c` | The WRAM bridge of the lockstep oracle differential (`--vmdiff`) out of `ct_vm.c`: the scene <-> 128 KB image sync, the write mask (`gWm*`) and its byte compare. What the game itself takes from an image is `src/core/room/ct_vm_seed.c`'s. |
| `field_lockstep.c`, `field_mapbuild_test.c` | The oracle inside Belthasar (`CT_FIELDLOCK`: one oracle frame per engine frame, the `CT_PROJECT` comparisons, the verdict), a seed state's VRAM and sound processor, and `--mapbuildtest`. |
| `apu_tape.c` | The cartridge's clock (`CT_APUTAPE`, `playthrough.py cmp --clock`): every store the cartridge's CPU made to the sound's ports, played back on its own cycle. It hangs on the sound by a table of hooks the game leaves empty, and needs nothing of the emulator: every build of the game has it. |
| `sound_reference.c`, `lockstep.c`, `timing_build.c`, `mixer_dsp.c` | The vendored SPC700/DSP behind `src/sound/reference.h`: run, compared with the sound machine cycle by cycle, timed for its cost table, and its mixer's state as the native one's. |
| `sound_fuzz.c`, `keep_check.c`, `mixer_replay.c` | `ct.exe`'s sound checks: the driver's fuzz, the kept music's, the mixer's replays. |
| `seq_xlat.c`, `seq_ppu.c` | `ct.exe`'s references: a `src/xlat/*.c` program run over the vendored 65816, DMA and PPU (`--xlatcmp`), and a stage's picture on the vendored PPU (`--seqppucmp`). |
| `ct_shadow.c` | `ct.exe --shadow`: routine-level validation against the oracle ([SHADOW_PROPOSAL.md](SHADOW_PROPOSAL.md)). |
| `ct_world.c` | `ct_world.exe`. |
| `viewer.c` | `ct_viewer.exe`. |

### The other folders

| File | Role |
|---|---|
| `tables/` | Generated, no data, tracked (`python tools/gen/pack_tables.py headers`, from the shapes): the header the engine includes for each `src/data/*.h` table (the real header in a normal build, its declarations in a data-free one), the data-free storage `tables_storage.c` with its layout asserts, and `tables_real.c` for `ct_tables_proof` ([ROM.md](ROM.md#the-data-free-belthasar)). |
| `data/`, `xlat/` | Generated from your ROM by `tools/setup.py`, never committed: the tables above and the translated stages ([Translated stages](#translated-stages)). |

Other top-level directories:

| Path | Contents |
|---|---|
| `snes/` | Vendored LakeSnes (MIT): the oracle's 65816, PPU, DMA, SPC700 and DSP, with the timing rule's hooks added. Every check's ground truth runs on it, so change it with care. A change to its state layout invalidates every `.state` file. |
| `assets/` | The Python asset pipeline, ROM -> `ct_assets.dat` (`extract_assets.py` and its modules; standard library only). `bridge.py` is a debugging bridge, not part of the pipeline. |
| `tools/` | Build, the regression suite, the disassembler, the oracle wrapper `ct.py` + `ctlib`, the generators (`gen/`), the recipes and fixtures, and about 200 `*_cmp.py` comparison tools that grade one behaviour against the oracle. Index: [tools/README.md](../tools/README.md). Python packages: [requirements.txt](../requirements.txt). |
| `vorbis/` | Vendored minivorbis (libogg and libvorbis in one header, BSD): reads a pack's OGG songs, for `src/mods/oggfile.c` alone. Unmodified, and held so by `tools/ogg_song_check.py`. |
| `tests/` | Tests outside the suite: `test_host_tools.py` (the build driver and the macOS packager, ROM-free; the CI runs `python -m unittest discover -s tests`), `test_regress_stop.py` (a check stopped by its limit or with the suite leaves no process running), `test_regress_lock.py` (one suite at a time in a tree), `test_cart_key_env.py` (the cartridge's kept runs are not keyed by the cache's own settings), `test_endings_cart_cache.py` (a cartridge run stopped half way is not kept), `test_regress_player_files.py` (a check reads neither the player's options nor their save), `test_oracle_cache.py` (two oracle runs that write one path at the same time are each stored whole), `test_workdir.py` (a tool's folder is the same for the same run: `tools/ctlib/workdir.py`), `test_field_picture_cut.py` (`tools/field_picture_cmp.py` from a frame inside a leg), `test_layer_check.py` (the raw offsets `tools/layer_check.py` counts), `test_mutation_compile.py` (`tools/mutation_compile.py`'s verdicts), `test_regress_areas.py` (every check has an area), `test_regress_route.py` (a check of a few legs graded on the whole route's run), `player_files_ask.c` (the `ct_player_files` target), `tables_proof.c` (the `ct_tables_proof` target) and `spc700_lengths.c` (`tools/spc700dis.py`'s opcode lengths against `snes/spc.c`). |
| `disasm/notes/` | The reverse-engineering dossiers. |
| `docs/` | This documentation. |
| `android/` | The Android app's Gradle project and `CMakeLists.cmake` ([ANDROID.md](ANDROID.md)). |
| `platform/macos/` | The macOS bundle's `Info.plist` ([MACOS.md](MACOS.md)). |
| `switch/` | The Switch build's `CMakeLists.cmake` ([SWITCH.md](SWITCH.md)). |
| `.github/` | The CI (`workflows/ci.yml`: the ROM-free build and suite on Linux and Windows, and on macOS by hand; [TESTING.md](TESTING.md#the-github-ci-githubworkflowsciyml)), the release workflow, the Switch build's, the issue and pull request templates. |
| `.claude/` | The playbooks (`skills/`), the attract audit agent (`agents/`), the no-invention mandate and the cloud session hook, for the coding agents and for humans ([CONTRIBUTING.md](../CONTRIBUTING.md#workflow)). |

Not tracked, made on your machine: `build/` (the CMake output; `CT_BUILD_DIR` names another tree), `third_party/` (SDL2,
Dear ImGui and the Vulkan headers, fetched by `tools/get_*`), `saves/` (the suite's states, from `tools/fetch_saves.py`
and `tools/fixtures.py make all`), and at the root the ROM, `ct_assets.dat`, `ct_tables.dat` and the scratch that oracle
work leaves there (all ignored by `.gitignore`).

## The field

The field is the bulk of the game and of the engine.

- **Event-script VM.** Every object in a location has a script. The ROM's scheduler builds a queue each frame
  (`C0/59D9`) and its runner (`C0/5A46`) gives each object a *visit* that runs ops until one yields. Ops dispatch
  through the jump table at `C0/5D6E`, with the direct page at `$0100`. The engine reproduces the queue, the
  visits and the yields, and keeps the scripts' state in the same WRAM addresses the ROM uses, so the oracle's RAM
  and the engine's can be compared byte for byte.
- **Who runs the ops.** The live VM in `ct_vm.c` enters scripts three ways: the init pass `runFunc` (`C0/58ED`, each
  object's init on a location load), the event runner `step()` (`C0/5A46`, with `applyEffect()` and `moveOp()` for
  the effect and movement ops), and `CtSceneRunObj0Slot1` (`C0/595C`, obj0's slot-1 function after a load, a menu
  exit or a battle return). Many op bodies are shared families in the `vm_ops_*.c` files (`CtVm*Family`), which the live VM calls
  through `vmSharedOp` and which the graded runner `CtFieldRunnerOne` (`vm_runner.c`) calls too. `--sweepops` grades
  `CtFieldRunnerOne` against micro-execution of each ROM handler (216 opcodes, 12,960 of 12,960 cases byte-exact over
  the whole 128 KB of work RAM), and `ct.exe --shadow` grades it against the oracle's own calls. A fix to an op in a
  shared family reaches both; an op whose live arm is still private to `ct_vm.c` has to be changed there and is not
  graded by the sweep ([disasm/notes/live_vm_op_gaps.md](../disasm/notes/live_vm_op_gaps.md); the history:
  [disasm/notes/vm_two_implementations.md](../disasm/notes/vm_two_implementations.md)).
- **Location loads** follow the ROM's own sequence: the default fill of every object (`C0/571A`), the init pass,
  the four WRAM clears (all DMA), the map and collision planes. Work RAM is process-lifetime, as on the console
  ([disasm/notes/wram_load_census.md](../disasm/notes/wram_load_census.md)).
- **Movement, collision, drawing.** The mover chain, the z-planes and slopes, the solid scan, the draw list (the
  ROM's linked list in 4-line bands, not a sort by Y), per-unit sprite priority, and OAM assembly are each ported
  and checked by their own sweep.
- **Windows and effects.** The textbox machine (`C0/1F87`), the iris (`C0/21E1` + `C3/0077`), the window wipe, the
  caption plane, colour math, animated tiles and palettes.

## Battle

`battle.c` runs the battle module on the same work RAM image the ROM uses, so staged blocks and per-frame state can
be compared with the oracle. It covers the boot and staging from the field (`CF/FB65`, `C1/8000`), the main loop
with its two waits per iteration, the ATB, the menu pass (one key every four frames), the action pipeline (one
effect tail `C1/DCFD` for every attack), techs including dual and triple techs, items, the status machine, the enemy
AI (the ROM's condition walk and resolvers), counters, death dissolves, rewards and level-ups, and the exit back to
the field. The census tool `tools/battle_ab.py` fights every enemy on both sides and compares the result.

## Menus

`menu.c` holds the X-menu (Item, Equip, Tech, Config, Save, Form), shops, the naming screen's data and the load
screen. Each screen is a port of its ROM handler in bank `$C2`, including the slides, scrollbars, cursors and the
frames each transition takes.

## Overworld

`world.c` ports the bank `$C2` world engine: the camera and its streaming of the tilemap ring, the lead's mover and
collision on a torus, the ambient-object VM (birds, boats, the fair), the ferry, the party followers, the zoned music
grid, the colour math per world, and the window effects.

## Audio

The game's sound program runs on the SNES's sound processor (the SPC700). `audio.c` does the CPU's side natively:
it uploads the bank `$C7` driver, loads songs and samples into sound RAM the way the ROM's loader does, sends
commands through the four I/O ports, and prices each transfer on SPC time under the timing rule. The sound processor's
side is native too (since 2026-10-18, [DECISIONS.md](DECISIONS.md)): `src/sound/driver.c` is the driver's program
routine by routine, `src/sound/machine.c` runs it on its own clock with the timers and ports, and `src/sound/mixer.c`
is the S-DSP; the output is the same PCM as LakeSnes's SPC700/DSP, run one frame per displayed frame. That vendored
core stays as the reference (`CT_AUDIO_SPC=ref`, and `CT_AUDIO_SPC=lockstep` to compare the two instruction by
instruction).

## Translated stages

A few ROM programs depend on the CPU's clock in a way a clockless port cannot reproduce. Examples are the
motorcycle race, whose bike frames land in VRAM 5 to 15 frames after their decompression by cycle count, and
transitions whose scanline edges come from a generator that reads the PPU's beam counters. For these the project
chose (2026-09-14) to translate the program: `tools/gen/xlat.py` turns each instruction the stage executes on the
oracle into one labelled line of C, and `seq_xlat.c` runs it over the vendored 65816, DMA and PPU.

Under the decision of 2026-10-09 (no emulation) each was replaced by native C in 2026-10-17/18, and `Belthasar` links
none of them. The translations stay in `ct.exe` as references the native code is graded against:

| File | Program | Native replacement |
|---|---|---|
| `src/xlat/seq_c3.c` | The `$C3` sequence stages (the race and others), with their overlay in `$7E`. | `src/core/stages/seq_race.c`, `seq_ending.c`, `seq_entry*.c` and their `*pic.c` |
| `src/xlat/wipe_c3.c` | The field's window wipe (`C3/01E4` and its seed routine `C3/02DD`). | `src/core/room/wipe.c` |
| `src/xlat/owwin_c6.c` | The same window routine called from the overworld (`$C6:E241`). | `src/core/room/wipe.c` |
| `src/xlat/gwarp_fd.c` | The gate warp effect (bank `$FD`). | `src/core/stages/seq_gwarp.c` |
| `src/xlat/hdma_fd.c` | The HDMA table builder `FD/C2C1` (`--hdmafuzz`). | `src/core/room/hdma_table.c` |

`tools/gen/xlat_all.py` makes all five from the ROM: it runs the oracle's unique traces from the recipe states and
then `tools/gen/xlat.py` with the options each file was made with (`tools/gen/manifest.json`; made from the recipes
since 2026-10-11). They are exact by construction and graded per instruction against the oracle (`ct.exe --xlatcmp`).

## The frontend and the mods

- **Presenter.** The program composes a 256x224 picture (wider in widescreen) and hands it to `present.c`, which
  draws it through SDL_Renderer, OpenGL 3.3 or Vulkan, placed by the scaling and aspect options. A backend that
  fails to start falls back to SDL_Renderer. With nearest filtering the three backends give identical pixels
  (`tools/backends_compare.py`, which needs a GPU and is not in the suite). Where a window's line falls exactly
  between two of the picture's (1280x720: line 22 and every 45th after it) Vulkan may take the other of the two.
- **Overlay.** `overlay.cpp` draws the options with Dear ImGui over the paused game; `settings.c` stores them.
- **Mods.** These are the options that go beyond the cartridge. They are opt-in, and the ROM-accuracy rule does not
  bind them ([DECISIONS.md](DECISIONS.md), 2026-10-10):
  - *Internal resolution* (1x to 4x) and *frames between*. `motion.c` records which owner each pixel moves with:
    a map layer at its own scroll, the caption plane, an object, or a screen-fixed element. It then redraws the
    frame at k times the resolution, or at a fraction t between two logic frames. `fieldnative.c` and the
    overworld's native drawer go further and redraw from the layers and sprite pixels directly. At t = 256 and 1x
    each must equal the composed frame (`CT_NATIVECHECK`).
  - *Follow the screen's refresh*. With VSync on a screen of about 60 Hz, one game frame per refresh in place of the
    host's own 60 Hz clock, the sound resampled to the screen's rate (`hostDisplaySync`, `hostSyncSound` in `host_pace.c`;
    [host_display_sync.md](../disasm/notes/host_display_sync.md)).
  - *Widescreen*. The field, overworld, title and battle arena are composed wider than 256 columns, and the middle
    256 columns must equal the vanilla picture (`tools/widescreen_check.py`). Menus are pillarboxed.
  - *Free sync*. Waits that exist only because the hardware was busy (song uploads, load stalls, the menu reload's
    black frames) cost no frames.
  - *No sprite limits*. The SNES draws at most 32 sprites and 34 of their 8-pixel slivers a line; the mod draws them all, in
    every picture backend (`obj_limits.h`). The engine's OAM does not change.
  - *Ignore the SNES's limits*. One switch for the free sync, the instant uploads, the music that keeps its voices, no sprite
    limits and the filled bottom lines (`CtSettingsIgnoreSnesLimits`). The file keeps the five, not the switch.

## Where the reverse-engineering notes live

- [`disasm/notes/`](../disasm/notes/): about 315 dossiers, one per mechanism, named by subsystem (`battle_*`,
  `field_*`, `menu*`, `ow_*`, `audio_*`, ...). Each cites ROM addresses and oracle measurements and lists its open
  questions. Start with [events.md](../disasm/notes/events.md), [scenes.md](../disasm/notes/scenes.md),
  [field_tick.md](../disasm/notes/field_tick.md), [battle_loop.md](../disasm/notes/battle_loop.md) and
  [oracle_logical_frames.md](../disasm/notes/oracle_logical_frames.md).
- [`disasm/notes/patches/`](../disasm/notes/patches/): measured changes that are saved but not applied, with the
  reason.
- Comments in the C cite the ROM routine each block ports (`C0/5A46`, `CD/0340`), and usually the dossier.