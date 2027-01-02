# Decision log

The decisions that shaped BelthasarProject, newest first. Each entry gives the date, the decision, why it was taken, its
consequences, and where it lives. "The owner" is the project's owner. Most of the code was written by coding agents
under the owner's direction, and an entry says when a choice was the owner's, when the owner delegated it, and when
it was derived from measurement. The owner's words are quoted in English translation.

The binding text of the rules is in [CLAUDE.md](../CLAUDE.md). The timing model is explained for newcomers in
[METHODOLOGY.md](METHODOLOGY.md#4-the-timing-rule-zelda3s-model).

---

## 2027-01-02: The final goal

**Decision (owner).** "A Chrono Trigger that behaves the same way as on the SNES, but without its couplings and technical limitations. The
code must be organised, human-readable and simple."

**Consequences.**
- The five parts once left for after 1.1 (the state by name, the fight's figures from their list, one script machine, a file format for
  F5, the prices of the loads) are in 1.1, as he decided on 2027-01-01
  ([DECOUPLING_PLAN.md](DECOUPLING_PLAN.md#the-five-parts)).
- Typed storage no longer waits for a mod (the entry of 2026-12-23 below). Views come first; then a pilot moves the characters' sheets
  into storage of their own.

## 2027-01-01: What version 1.1 is

**Decision (owner).** Version 1.1 is the complete decoupling from the SNES's structure together with the code put in order, and the
packs -- songs, sound effects, texts and the techs' art -- come in the same version.

**Consequences.** Thirteen steps, each proved by the program playing the same as before it
([DECOUPLING_PLAN.md](DECOUPLING_PLAN.md#version-11-the-rest-of-it)); the packs are X15 of [ROADMAP.md](ROADMAP.md#4-mods).

## 2026-12-26: One picture more or less where a room and a fight change places

**Decision (the coordinating session's, under the owner's decision of 2026-10-09 on synchronisation).** Where a fight begins the
port shows one picture for two frames, and where it ends it passes over one. That is a known limit of the drawing and stays.
Every picture shown is the cartridge's, and no state, roll or length differs. In the demo only the way back from Magus's fight
shows it (cartridge f2144); elsewhere the picture stands still there.
- **The cause.** What a frame computes is on the cartridge's screen two pictures later, but for what HDMA reads live in a fight
  (the mosaic, the bands), which is one. The port shows a room in the frame that computed it, and a fight one frame later, so that
  the sprites stand behind those lines as on the cartridge.
- **A, the fight as near as the room: not possible.** The live lines would come from a frame not computed yet.
- **B, the room a frame later: not taken.** The player's pad would answer 17 ms later in every room.
- **C, the missing picture shown at the exit: not taken.** The game would stand a frame at each fight and grow longer than the
  cartridge, or the entry would have to run two frames in one.
- **The limit is only this.** A picture shown twice or passed over at that change. A wrong point in a picture that is shown is a defect.

**Where.** disasm/notes/battle_boot.md, "THE PICTURE AT THE CHANGE"; battle_picture_lags.md sec. 3; battle_end.md, "The attract's
last event"; tools/demo_known_differences.json; the check `battle-picture-seq-party-falls-return-vs-cartridge`.

## 2026-12-24: A save an earlier version damaged is repaired as it is loaded

**Decision (delegated by the owner).** Played without a ROM file, versions up to 0.37.0 lost data the cartridge keeps: from
0.25.0, op D5 wrote an item over a character's number (#487); from 0.36.0, op 66 cleared eight story flags for one (#491). The loss went into the
save. Loading such a slot now puts back what can be told apart from a sound save: the characters' numbers, the Masamune (into
the bag), and the story flags that block the Millennial Fair, the queen's rescue and the return from 600 A.D.
- **An exception to "as the ROM does"**, for harm of the port's own making only. The cartridge makes none of these states, and
  every rule states what marks the damage.
- **Always on, with no option.** Who needs it would not know to turn it on.
- **In an interactive run, from the Load screen, and nowhere else**: not during play, not from a snapshot, not headless.
- **New Game + from a damaged save** puts the characters' numbers right and nothing else: the rest does not pass to the new game.
- **The file changes when the player saves.** The file as it was is copied beside it first, never over an earlier copy. With no
  copy possible the game is saved all the same, by a whole new file put in the old one's place, and the player is told; if that
  fails too (a full disk) the old file stays as it was and the message is NOT SAVED.
- **The player is told**, in a few lines over the picture.
- **Left out:** two more flags whose loss traps the player where the game cannot be saved, and what leaves no mark: Masamune
  given up when a later scene wrote over the mark, the gold the Blackbird took. Nor are the
  weapons the numbers became in the bag (item 04, a Lode Sword, for Frog) taken away: they may be the player's own.

**Where.** `src/core/menu/save_repair.c`; `fieldSaveRepair` and `fieldSramStore` in `src/app/field_state.c`; disasm/notes/save_write.md, "Repair".

## 2026-12-24: The scenery in an art pack

**Decision (delegated; the owner may still change the format).** The scenery of an art pack is one picture a graphics packet
of the ROM, `map/<sheet>.png`, at the pack's scale.
- **The unit is the packet's 8x8 character**, not the metatile and not the room: 202 sheets hold every place of the game, and a
  tile drawn once is right wherever it is used. The reader is also told the metatile and the corner a character stands in
  (`artmap.c CtMapArtTile`), so a drawing of one metatile can be laid over the sheets later without another change below it.
- **The colours are the game's numbers** (an indexed file that kept the exported palette): a character is shown in up to six
  palette rows, and every row, fade and tint is right by itself. The export writes beside each sheet in which rows each
  character appears, and which locations use it.
- **Or colours of the picture's own**, for one palette row that its file name gives (`map/<sheet>.row<r>.png`), several a sheet if the
  artist wants: each pixel follows the nearest of the game's colours of its character, by the figures' rule (`src/mods/tone.h`), through
  fades, other locations and the rows that have no picture. In the name, so that a mis-saved indexed file is refused and not
  taken for this.
- **Kept out of the frame.** The 256x224 picture is composed as always, and the scenery's art is laid on the enlarged one where
  the frame still shows the map. Rejected: composing the frame itself at the pack's scale (every pass that reads a pixel of
  the map, the sprites', the windows', the fights', would have needed a second form).

**Where.** `src/mods/artmap.c`, `src/mods/maphd.c`, `src/app/field_maphd.c`; [ART_PACKS.md](ART_PACKS.md); [field_tile_ids.md](../disasm/notes/field_tile_ids.md).

## 2026-12-23: The object list is recorded beside the OAM placement

**Decision (delegated, the entry of 2026-12-22 below).** The field's and the fight's placements write down, where an object
becomes OAM entries, which object it was and which entries it got. The readers that need to know whose an entry is ask that
list; the picture goes on being drawn from the OAM. In four steps, one pull request each:
1. the field's list, and a check that rebuilds the OAM mirror from it;
2. the field's readers of identity (the art packs, the frames between, `CT_IDCHECK`) move to it, and the tag table goes;
3. the fight's builder records its own, and the pieces stop finding their entry by its place on the screen. The list's answer is
   printed beside today's first, and takes over only when no picture differs;
4. the widescreen's sides ask it which objects the ROM draws.

**Why.** Measured on the cartridge, the field's OAM is a copy of the objects' records in the draw list's order, so a recording is
enough: nothing has to be placed again. The entries lose only identity, and one reader in the fight guesses it back.

**What stays as it is.** The drawers, on the OAM: the line limits, the cut pieces and the order between the runs live there. The
two placements, byte-exact ports with sweeps on them. The overworld, which already keeps such a list. The `$C3` stages and the
title, whose sprites name no object. The menus, which read no OAM. The field and the fight share no walk: their orders and
their cuts differ.

**Where.** `src/core/room/draw_list.c`; [object_list_above_oam.md](../disasm/notes/object_list_above_oam.md); [DECOUPLING_PLAN.md](DECOUPLING_PLAN.md), P3.

## 2026-12-23: The field's map is drawn from its cells, where the frame looks

**Decision (delegated).** The field no longer composes the whole map at every change of it. The map's three layers are
grids of cells, and the picture is composed from them a 32x32 block at a time, for the part a frame reads.
- **Why.** The whole map was composed again on every palette or tile change: about 2,200 times in the demo's 9,000 frames,
  a quarter of the port's processor time, for a picture of which the screen shows a small part. The grids are also what a
  mod of the scenery needs: a cell knows its tile, a composed pixel does not.
- **Kept.** The passes still read a canvas of the room's size, so none of them changed. A pass that reads outside the
  frame's rectangle asks for it first.
- **Rejected.** Drawing each screen pixel from the cells directly: every pass that asks what lies under a pixel (the
  sprites, the windows, the frames between) would work it out again.
- **Since 2026-12-24** a change of the map (a colour, an animated tile) composes again only the blocks with a cell that looks
  different, and so do the layers' pictures the frames between and the art packs read: most changes touch a few cells, or none.
  `CT_MAPVERIFY` compares what was kept with the whole drawn from nothing (`tools/map_keep_check.py`).

**Where.** `src/render/map_layers.c` (`CtMapCanvas`), `src/app/field_frames.c` (`fieldMapNeed`); [DECOUPLING_PLAN.md](DECOUPLING_PLAN.md), P3.

## 2026-12-22: The art packs' format

**Decision (delegated, the entry below): the format of an art pack** ([ART_PACKS.md](ART_PACKS.md)).
- A folder of PNG files, one a frame of a sheet, named by the ids the frame gives a figure. No archive and no index: an
  artist opens, replaces or deletes a file and sees the result.
- One pack at a time, one scale a pack (1 to 4, the internal resolution's range).
- The exported pictures are indexed in the figure's own palette, so every fade, tint and palette change of the game applies
  to them unasked.
- **Colours of a picture's own** (step 5, the same day). A picture that kept the sheet's palette says places in it; any other
  shows its own colours, with as many levels of transparency as the file has. The file decides, not an option in
  `pack.ini`, so a pack can mix the two and what an artist saves is what shows. A palette change of the game reaches such
  a pixel through the nearest of the figure's twelve colours: the pixel takes that colour's change and keeps its distance
  from it, times what the change left of the colour's light (or of its distance from white, the smaller). A fade of the whole
  palette comes out as if the picture had been in it, black gives black and white white whatever the pixel's colour, and a
  pixel of the figure's own colour comes out exact. Rejected: the same channel by channel (the first form: a channel that
  is 0 in the followed colour never changes, so a figure faded to black kept a green ghost), adding the difference (a fade
  to black leaves the brighter shades grey), and showing the colours unchanged (a figure in a dark room would glow).
- A picture has the frame's box and stays inside the game's 16x16 pieces, which is what says where it shows and what covers
  it. A file of another size is refused and named, never stretched.
- A figure is drawn whole from the pack or whole from the game.
- **Between frames** (step 6, 2026-12-23) a figure's art is laid once, at the figure's place at that moment, in whole
  pixels of the enlarged picture, over a frame made without it. Rejected: moving the finished picture's pixels, art and all
  (what a figure uncovers behind it would be a guess at the art's finer edges).
- The PNG reader and writer are the project's own (250 lines, `src/mods/png.c`): no library on any of the five platforms.
- The game's art is exported from the player's own data file, on the player's machine. The project ships no pack made from
  it.

**Where.** `src/mods/artpack.c`, `src/mods/hdraster.c`; [DECOUPLING_PLAN.md](DECOUPLING_PLAN.md), "P6, step by step".

## 2026-12-22: The order of the work is delegated until the roadmap is complete

**Decision (owner).** "You can decide the project's order of implementation, only asking me when the current roadmap is
complete."

**Consequences.**
- The choices [DECOUPLING_PLAN.md](DECOUPLING_PLAN.md) still left open (the field and the battle drawn straight from the
  layers, the object list recorded before the OAM placement, typed storage in P5, the shape of the first HD pack in P6)
  are made by the agents and written down here or in the plan as they are made.
- The mandate, the timing rule and the mods' terms (off by default, vanilla byte-identical) are unchanged: this
  delegates the order and the design, not the game's behaviour.

## 2026-12-23: The decoupling plan's sound seam is closed; typed storage waits for a mod that needs it

**Decision (delegated: the owner left the order and the shape of the roadmap's work to the agents).** P4 is done as it
stands, and P5 does not start. (P5 is open again since 2027-01-02, by the entry above.)

**Why.**
- P5's condition is that an extension needs more than the 128 KB image can hold. The survey went through every planned
  one (art packs, the margins, the extra lines, the frames between, wide menus, another sound backend) and none does.
- The first candidate, the sound driver's page, would gain nothing: one owner, a closed bank, and the image would stay the
  truth between calls.
- P4's mailbox stays in the image because its arguments are sticky in the ROM.

**Consequences.** P5 opens again with an approved mod that wants a 65th object, a fourth party member, a room past 64 x 64
tiles, or rules in finer coordinates than 1/16 pixel. Its gate must then say where a state the image cannot hold is saved
(F5 / F9 write a raw image, the save file is the cartridge's 8 KB).

**Where.** [DECOUPLING_PLAN.md](DECOUPLING_PLAN.md) P4 and P5; disasm/notes/p5_storage_survey.md.

## 2026-12-15: Decouple the engine from the SNES, all the way, before 1.0

**Decision (owner).** The engine moves to the layered shape of [DECOUPLING_PLAN.md](DECOUPLING_PLAN.md) (ports and
adapters: the core in the middle; the renderers, the sound and the oracle's verifiers at the edge). The four questions
were answered as follows:
1. **When:** before 1.0.
2. **How far:** to P6. That covers typed storage where an extension needs it, the asset overrides and a proof-of-concept
   HD backend.
3. **The UI in the frame:** widgets. Text, menus and the HUD are lifted out of their tile surfaces.
4. **The frame's module order:** as proposed: field, battle, overworld, stages, title, menus.

**Consequences.**
- Every phase keeps the vanilla game byte-identical on the oracle (pixel-identical for the frame's reference backend).
  The mandate is unchanged: the seams are cut where the ROM itself changes from game terms to hardware terms.
- The widgets are no exception. Their structure is the ROM's own: the window programs and list screens of bank C2, the
  textbox machine C0/1F87, the battle HUD CD/05B2. The reference backend lowers them to the same tiles, pixel-identical.
  A widget is never a layout drawn to look right.
- P0 starts now. P1 waits for F11 (one VM), so the field's state moves once.

**Where.** [DECOUPLING_PLAN.md](DECOUPLING_PLAN.md); [ROADMAP.md](ROADMAP.md).

## 2026-12-14: Version 1.0 means the main route

**Decision (owner).** Belthasar is 1.0 when the main story plays from New Game to "The End" with every leg of the
graded route the cartridge's (`playthrough-legs-on-the-cartridges-clock`, legs 00-160). The side quests, the other
parties and the other endings are not part of the criterion. Picked from three choices: the main route, the main route
plus the side quests, or everything.

**Consequences.** The main route already meets the bar, so 1.0 waits on the open release items (ROADMAP section 1),
not on more legs. G1's side-quest branches go on after 1.0 as coverage, and a player report from outside the route
is a bug to fix, not a release blocker.

**Where.** [ROADMAP.md](ROADMAP.md) section 1; the route and its ledger,
[disasm/notes/playthrough_leg_ledger.md](../disasm/notes/playthrough_leg_ledger.md).

## 2026-12-10: The legs' audit is closed; the load clock and the sound's pace stay timing

**Decision (owner).** The audit of the playthrough's legs against the cartridge is closed with every differing frame
classified, and both earlier timing decisions are kept: the NMI-off load clock (2026-10-13, below) and the sound's
pace, the SPC fade lattice and the rolls it moves (2026-11-07, below) stay timing, not reproduced.

**Consequences.** No difference is left open in that audit. A difference found later is a port bug until it is shown to
belong to one of the recorded classes.

**Where.** [disasm/notes/playthrough_leg_ledger.md](../disasm/notes/playthrough_leg_ledger.md), "The audit of the legs:
CLOSED" (e12417e).

## 2026-11-07: Random rolls moved by a timing artefact are timing

**Decision (owner, option 2).** A battle exit's release follows the SPC fade lattice, which follows the song uploads'
pace in bank `$C7` to a few hundred cycles; the port lands it 1-2 frames off, the play clock `$0400` with it, and
`C0/0C70` seeds the field's `$01F8` cursor from that clock, so later rolls differ (other robot paths, another fight).
This is not reproduced: no beam-clock HDMA alignment, no access-by-access pricing of `$C7`. The game works the same
way with other rolls.

**Consequences.** The playthrough harness grades on the cartridge's clock so a replayed pad still fits (`tools/playthrough.py
--clock` feeds the port's SPC the cartridge's stores); the game itself never does.

**Where.** CLAUDE.md, "Random rolls moved by a timing artefact are timing";
[disasm/notes/battle_exit_fade_poll.md](../disasm/notes/battle_exit_fade_poll.md) (28ccdba).

## 2026-11-06: Not only widescreen -- the game at any resolution

**Decision (owner).** "It will not be only widescreen: we will really support the game running at different
resolutions." The widescreen becomes a picture whose size in SNES pixels follows the display, more lines as well as more
columns than 256 x 224, shown at an exact integer scale with no border (ROADMAP X13). First, at once: the **overscan
scale** a player asked for (GitHub issue #9) -- the next integer scale up, cutting only lines the game keeps empty.

**Why.** An exact integer scale of 224 lines leaves a border on every common display (1080 = 4.82 x 224, 2160 = 9.64 x
224). Cutting fixes it now; more lines fix it everywhere, without cutting.

**Consequences.** The 2026-10-23 entry's "the port keeps 224 lines" was about the Steam release's 192-line crop, which
stays unported; a picture taller than 224 is now the plan. The ROM's vertical camera still decides the 224 in the middle.
What fills the extra lines past a room's top and bottom, and the menus' layout, are open (ROADMAP X13).

**Where:** `hostDstRect` in `src/app/field.c` (the overscan scale), [WIDESCREEN.md](WIDESCREEN.md#the-overscan-scale);
ROADMAP X13.

## 2026-10-23 / 2026-10-24: The widescreen follows the Steam release

**Decision (owner).** "All our widescreen must be based on it" -- the Steam release (2018-2023):

- **Its camera, not its phone heritage.** The 256 columns always centred on the ROM's camera, and past a room's edge
  its margins (the scenery expansion). Not its 192-line crop or its own vertical camera, made for a phone's screen: the
  port keeps 224 lines and the ROM's vertical camera. The owner draws the art the margins leave short.
  (2026-10-28: the Steam camera is CLAMPED to the room -- its 0x55A020 -- so the room's edge stands at the wide
  screen's edge; the port follows with its own side width. [WIDESCREEN.md](WIDESCREEN.md#the-camera-the-steam-releases).)
- **Backgrounds go on, scenes do not.** Past an edge only a layer the ROM marks as a background continues; a scene is
  never copied or mirrored ("in the attract's scene where the robot falls on the party, no"). Where the Steam release
  draws scenery over a background, without its margins the side ends black (42 locations, numbers only).
- **The Steam data stay the player's.** `ct_wide.dat` is made from the player's own copy, on the player's machine; the
  setup does it when it finds one, and the option is off without it. The reader of the Steam archive and the
  location list are published (the owner, 2026-10-24); no Steam data are.
- **Art direction where the cartridge's picture would show a seam in the wide one** (Magus's castle's sky 5 lines
  higher; the Black Omen panorama's machinery left out of the sides), and the frames between place every moving thing
  at a continuous place that never runs ahead of the game.

**Where:** [WIDESCREEN.md](WIDESCREEN.md); ROADMAP X4-X11.

## 2026-10-22: Nothing may depend on one machine only

**Decision (owner).** "Nothing may depend on one machine only." Every state a check reads, and every input the build
needs, is made on any machine from the player's own ROM: by a recipe that drives the oracle from power-on
(`tools/fixtures/`, `tools/recipes/`), or downloaded from a public source and verified by SHA-256
(`tools/third_party_saves.json`, `python tools/fetch_saves.py`). A capture that exists only on the owner's machine is
not an input.

**Why.** A check that reads a local capture SKIPs in every other clone, a cloud session included, so it tests nothing
there, and the capture cannot be published.

**Consequences.** On 2026-10-22 the five largest families of private captures became recipes (the cathedral's party,
the attract's first cut, the rest family and the late game, GATO's fight); the last capture followed on 2026-10-23, so
`tools/private_captures.json` is empty. `tools/input_provenance.py` (the check `inputs-come-from-recipes-or-sources`)
fails on a check that reads a state from none of those sources, and the list of private captures only shrinks.

**Where:** [CLAUDE.md](../CLAUDE.md) (Infrastructure), [CONTRIBUTING.md](../CONTRIBUTING.md#workflow) step 6,
[TESTING_OVERVIEW.md](TESTING_OVERVIEW.md#where-a-checks-state-comes-from).

## 2026-10-21: The attract vehicle plays the power-on

**Decision.** The suite's attract vehicle, a cold `Belthasar --scene 433` with no seed, had been recorded as the owner's
call ("Decisions waiting for the owner"). It started inside loc 1B1 with a cold sound processor,
22 ticks of the play clock off the cartridge's, while only `--boot` matched the cartridge from power-on. Since
2026-10-21 that start plays the power-on itself on a blank cart: the reset's driver upload, scene 0's boot script and
1B1's load with its sound posts. Its frame 0 is the power-on run's frame 91 (`ATTRACT_FRAME0`, `src/app/field_setup.h`); the 91
frames before print as f-91..f-1.

**Why.** A sound handshake could land a frame off where the cartridge's did not (1C00 and 7D00 +1, and a `18 FF` post
the cartridge never makes), because the vehicle's SPC had its own history.

**Consequences.** The vehicle's frame f is the cartridge's power-on frame f + 91, and every attract load takes the
cartridge's frames. Checks re-anchored: 35 in 014bb4e, 43 in 404971a (the power-on ported: `--boot` and the cold
start begin at the reset).

**Where.** `src/app/field_setup.h` (`ATTRACT_LOC`, `ATTRACT_FRAME0`), `src/app/field_setup.c`; [TESTING.md](TESTING.md#the-attract-vehicle-belthasar---scene-433-from-cold);
[disasm/notes/boot_loader.md](../disasm/notes/boot_loader.md) sec. 10.

## 2026-10-18: The sound processor in C

**Decision (owner).** The game must not need the ROM once `ct_assets.dat` is extracted, and the sound came first: the
cartridge's sound driver ran as ROM code on the vendored SPC700, which is emulation (2026-10-09). The frames the game
waits on the sound processor (a song's upload, a command's echo) are part of the vanilla game, so the C keeps their
exact cost. An instant upload is a mod (the F1 overlay's SNES limits tab, off by default).

**What was done.** The sound processor's whole program in C: the driver routine by routine (`src/sound/driver.c`),
run on its own clock with the timers and ports (`src/sound/machine.c`), and the S-DSP (`src/sound/mixer.c`); the
songs, samples, instruments and effect sets as assets. Its PCM is identical to the vendored core's
(`snd-machine-pcm-attract`, `snd-machine-pcm-quick`), and it is the default in `Belthasar` and on Android (753c98e,
2026-10-19). The vendored SPC700/DSP stays as the reference (`CT_AUDIO_SPC=ref`, `CT_AUDIO_SPC=lockstep`).

**Where.** `src/sound/`, `src/audio/audio.c`; [disasm/notes/audio_spc_driver.md](../disasm/notes/audio_spc_driver.md),
[disasm/notes/audio_mixer.md](../disasm/notes/audio_mixer.md).

## 2026-10-13: The load clock is a timing artefact

**Decision (owner).** A one-frame difference that comes from where a location load's NMI-off work ends against the
beam (enemy 07's and B9's `$AE93` frame at a fight's end, and the play clock and palette animation a step behind after
some loads) is closed as a timing artefact under the 2026-10-09 decision: the fight's outcome is the cartridge's, only
where the acknowledge falls against the beam differs. Matching it would need the object init's script runs priced op by
op.

**Where.** [disasm/notes/attract_leg_clock.md](../disasm/notes/attract_leg_clock.md) sec. 7b;
[disasm/notes/playthrough_leg_ledger.md](../disasm/notes/playthrough_leg_ledger.md) (the legs it closes). Kept on
2026-12-10, above.

## 2026-10-10: Public release as BelthasarProject

**Decision (owner).** Publish the project so others can collaborate:

- **Name:** BelthasarProject (first proposed as plain "Belthasar"), after Belthasar, the Guru of Reason who designed the Epoch. It keeps clear of the "Chrono" trademark, as
  Ship of Harkinian keeps clear of "Zelda".
- **License:** MIT, the same as LakeSnes (vendored in `snes/`) and zelda3.
- **History:** the public repository starts from one clean commit exported from an allowlist. The private history,
  which contains ROM-derived captures and generated tables, stays private.
- **Language:** everything in English: documentation, code comments, overlay strings and tool output.
- **ROM:** using the project requires your own dump of Chrono Trigger (USA), the No-Intro image (SHA-1
  `de5822f4f2f7a55acb8926d4c0eaa63d5d989312`, CRC32 `2D206BF7`). Nothing copyrighted is distributed.
- **Recipes:** every state that used to come from a private playthrough capture is rebuilt by the oracle from power-on:
  a pad script, optionally on top of a battery save that another recipe produced. None of the owner's saves is
  published. A setup tool replays the recipes from the user's ROM and regenerates `src/data/`, and the result must be
  byte-identical to today's private tables.
- **Gate:** publication waits until a clean-room build passes: export, fresh directory, setup with the ROM, build,
  suite.

**Why.** Legal safety (no ROM bytes, captures or savestates may ship) and an open path for contributors.

**Consequences.** The ROM check landed in C and Python (`src/assets/rom_verify.c`, `tools/ctlib/rom.py`); a leak scanner
(`tools/release/scan_rom_leaks.py`); LICENSE and CREDITS. Work in progress: the recipes, the setup flow, and moving
the generators into the tree ([ROADMAP.md](ROADMAP.md#1-the-public-release-and-what-it-left-open)). The audit behind it: 51 generated
headers (12 from the ROM alone, 2 from oracle runs from power-on, 37 from captured states), and 807 regression checks
(289 need only the ROM, 518 need state fixtures).

**Where.** [ROM.md](ROM.md), [README.md](../README.md), [LICENSE](../LICENSE), [CREDITS.md](../CREDITS.md).

## 2026-10-10: Mods are outside the ROM mandate

**Decision (owner).** "The rule of keeping the ROM's behaviour applies only to the game without 'mods', such as
widescreen, a change of resolution and a higher FPS."

**Why.** The mods exist to go beyond the cartridge. Holding them to byte-exact ROM behaviour made the frames between
(built on reprojection) and the widescreen's sides (objects the ROM deactivates outside its 256-pixel window) more
contrived than they needed to be.

**Consequences.**

- The vanilla game is every F1 option at its default plus every headless run. It keeps the full mandate, and the
  suite checks it.
- A mod (widescreen, internal resolution, frames between, free sync, and later ones) may draw, time or simulate what
  the ROM does not: a native layered renderer at fractional positions, extrapolation, or animating objects past the
  ROM's camera window.
- A mod must be opt-in, must leave vanilla byte-identical when off, and must say in its overlay tooltip what it
  changes.
- Native frames-between drawers for the field and the overworld followed, plus the widescreen battle.

**Where.** CLAUDE.md, "Mods are outside the mandate"; `src/mods/motion.c`, `src/mods/fieldnative.c`, `src/app/field.c`.

## 2026-10-09: No emulation in the port

**Decision (owner).** "I don't want anything to be emulation. Synchronisation differences caused by the technical
limits of the era need not be reproduced unless they influence how the game works. My goal for the future, in fact,
is to simplify systems that are currently more complex than they need to be on today's hardware."

**Why.** It came up when an agent proposed running the sound driver's code cycle-exactly on the vendored 65816 to
settle one enemy's battle exit. That exit lands 242 cycles past a vblank, and the frame it lands on depends on the
CPU/SPC phase. The project is a port: the C should implement the game's behaviour natively, and cartridge timing is
not a goal in itself.

**Consequences.**

- Never propose emulation as a solution: no cycle-exact cores, no running ROM code on the vendored CPU, no wider use
  of translated stages.
- The existing emulated pieces are debt to retire as they are touched: the five translated stages in `src/xlat/` and
  the vendored SPC700. The owner is asked before a large rewrite. (Done 2026-10-17/18: all six were replaced by native
  C and stay only as references; 2026-10-18 above, [ARCHITECTURE.md](ARCHITECTURE.md#translated-stages).)
- Timing-only residuals that come from hardware speed (the sound loader's clock, HDMA cost, a one-frame battle
  hand-back) are documented, not chased.
- The oracle stays the reference for behaviour (logic, state, RNG, data), and no longer for hardware-timing
  artefacts. This relaxes the timing entries below; the no-invention rule for behaviour still holds.
- This supersedes the older view in `disasm/notes/port_completion_plan.md` sec. 4 that running the SPC700 driver
  "is the correct call and not a gap".

**Where.** CLAUDE.md, "No emulation"; [ROADMAP.md](ROADMAP.md#3-debt-emulation-and-bakes-to-retire).

## 2026-10-09: The frontend, an in-game options overlay

**Decision (owner).** The owner asked for a way to choose how the game behaves (frame-perfect or free sync,
widescreen, higher resolution and frame rate, mods) and chose:

- an overlay inside the game, not a separate launcher;
- SDL2 + Dear ImGui, with OpenGL and Vulkan backends;
- a first version covering sync, basic video, controls and audio, widescreen and 60+ fps;
- an approved order for the picture work: internal scale, then frames between, then widescreen.

**Consequences.** The F1 overlay and `ct_settings.ini` (headless runs never read it); the presenter with SDL_Renderer,
OpenGL 3.3 and Vulkan backends; free sync; internal resolution; frames between; widescreen. Items that the free sync
mode keeps on purpose: the title's upload wait (it keeps the pendulum in time with the music), the menu-open stretch,
the battle return's four waits, the gate warp, and the cold reset.

**Where.** `src/platform/overlay.cpp`, `src/platform/settings.c`, `src/platform/present.c`, `src/platform/present_vk.c`, `src/mods/motion.c`,
`src/mods/fieldnative.c`.

## 2026-10-08 / 2026-10-09: The main thread's vblank-flag poll under the rule

**Decision (delegated by the owner: "make the best decision"; adopted as the default 2026-10-09).** Ops `DF`/`E1`
(`C0/3B71`) and `FF 96` (`C0/4181`) spin on `LDA $4210 / BPL` with the NMI on, and race the field NMI's acknowledge
(1 to 6 frames on the cartridge). Under the rule the race is decided for the poll: it sees the vblank that rises while
it waits, never one the NMI acknowledged before the op ran. The store therefore lands one frame after the visit, on
both sides.

**Why.** The first version (the store in the visit's own frame) let the spin see a vblank that the NMI had already
acknowledged, which is impossible at any CPU speed. It put the staff roll and the attract demo a frame early.

**Consequences.** It matched the engine's existing reboot without changing the engine, and closed the staff roll's
caption-plane offset. `CT_ORACLE_RDNMI=0` measures without it.

**Where.** CLAUDE.md; `snes/snes.c`; [disasm/notes/oracle_rdnmi_rule.md](../disasm/notes/oracle_rdnmi_rule.md).

## 2026-10-08: The keyboard is one SNES pad

**Decision (derived from the ROM).** Default keys map one-to-one to the pad (A=Z, B=X, X=A, Y=S, L=D, R=C,
Select=Backspace, Start=Enter). Running is the B button, which is what the ROM reads (`$00F8` bit 1, `C0/8925`). The
old Shift-to-run binding was an invention and was retired.

**Where.** `src/platform/settings.c`; [disasm/notes/field_dash_run.md](../disasm/notes/field_dash_run.md).

## 2026-10-01: The SPC under the rule, the infinitely fast CPU, and the rule as the default

**Decisions.**

1. **The SPC (owner, option A).** The sound processor runs one frame of SPC per displayed frame on both sides. While
   the rule holds the beam, the APU waits with it. A CPU that polls a busy SPC is waiting, so the handshake costs the
   frames the SPC needs. The engine waits on its own SPC at the same handshake points. *Rejected:* option B (the SPC
   keeps running through a hold). It put the oracle's sound ahead of the picture and ahead of the engine, which no
   player could reproduce: the race's sound drifted 1.8 seconds.
2. **The infinitely fast CPU (owner delegated: "do what similar projects do").** With the NMI on, the beam, the timers
   and the SPC advance only while the CPU waits. This is the zelda3 practice of running one iteration and its NMI per
   frame. It removed the last cases where a handshake's cost depended on where the CPU happened to be.
3. **The bank `$C7` exception (derived under that delegation).** The CPU's side of the sound transfer protocol runs at
   its real cost on both sides. At zero CPU time the transfer was wrong, both sides: the driver echoes a token before
   it reads the next two ports, and those ~35 cycles are the protocol's settle time. A boot upload got 3,776 of 6,144
   bytes wrong.
4. **The default flip.** The rule (NMI-on work free, the line cuts, the infinitely fast CPU, the virtual beam) became
   the default in the oracle's logical mode and in the engine. Every check family was triaged against it: 484 equal,
   149 re-pinned with evidence, 107 mechanical moves, 5 open items pinned as they were.

**Where.** CLAUDE.md, "The SPC under the rule" and "The infinitely fast CPU"; `snes/snes.c`; `tools/rule_flip/*.json`;
[disasm/notes/oracle_logical_frames.md](../disasm/notes/oracle_logical_frames.md) sec. 7.

## 2026-09-30: NMI-on work never costs frames; the battle's line-64 cut

**Decision (owner: "fix the decision").** CPU work done with the NMI on between two waits ends inside its frame on
both sides, however long it is: a heavy battle iteration, the battle boot (~3.7 million cycles), a menu or shop load.
The oracle holds the start of vblank until the main thread waits. Waits the ROM makes on purpose remain frames.

*Rejected:* charging floor(C / 357,368) frames per stretch, which brings lag frames back on heavy iterations and
needs the whole engine's cycle cost; and pricing the NMI's cost per scene.

**The line-64 cut (owner, option A).** During a battle action the NMI waits for scanline 64 (`CD/09AA`) and then
rewrites per-line records. Under the rule the beam holds at line 64 while that service runs, so its writes land on
line 64 on both sides. On the real cartridge they land about 20 lines lower, which is the CPU-timing class this
model removes.

**Where.** CLAUDE.md; `snes/snes.c`; `src/core/battle/battle_fx_ops.c` (`battleLineCut`).

## 2026-09-27: No exception, the zelda3 model is the rule

**Decision (owner).** "There is no exception at all. Remove the exception and do it like zelda3." Faced with the
measurements, the owner chose a **virtual beam that advances** for the animation drain.

- The animation drain `C0/CA76` stops on a raster deadline. Under the rule its beam advances with the pass's own
  visits: V = 0x38 + visits x 0x20, so two visits a pass at the ROM's default deadline.
- The event runner `C0/5A46` reads a fixed virtual beam V = 0 (the zelda3 literal), so it never stops early on either
  side.

**Why.** With V = 0 the drain never cut either, and the oracle itself then froze an object in one pose. That would
have made the defect canonical: the attract's bats and Zombor's legs lost their frames. The owner wanted the port
to look like the real game, through a model that is deterministic and equal on both sides.

**Where.** `src/core/room/ct_vbeam.h`; `snes/snes.c` (`snes_readBBus`); `src/core/room/move.c` (`CtAnimDrainPass`);
[disasm/notes/anim_drain_cad9.md](../disasm/notes/anim_drain_cad9.md) sec. 16.

## 2026-09-26: Both sides deterministic, and then equal

**Decision (owner).** The timing model means both sides are deterministic and then **equal**. "History" (a divergence
blamed on what ran before) is never an excuse; zelda3's standard is that the RAM is equal.

**Consequences.** The random seed routine `C3/02DD` was traced across the whole attract demo until all 377 of 377
calls matched the cartridge (`tools/seed_history_cmp.py`). On the way, the battle AI's condition walk and a battle
formula's use of the direct page were ported in full.

## 2026-09-25: NMI-off loads start at phase 0

**Decision (owner, option B).** CPU work done with the NMI disabled that spans frames (decompressions, block copies)
crosses 3 or 4 frame boundaries on the cartridge, depending on where in the frame it began. Under the rule every such
stretch starts at phase 0: C cycles cross exactly floor(C / 357,368) boundaries. The engine prices the same stretch
the same way.

**Why.** The overworld menu's stash (3.29 frames of block moves) crossed 3 or 4 boundaries depending on the world's
frame phase.

**Where.** CLAUDE.md, "NMI-off loads"; `snes/snes.c` (`g_ctLogicalLoads`); `src/core/room/field_cost.c`, `src/core/menu/menu_cost.c`.

## 2026-09-18: Adopt the zelda3 timing model in full

**Decision (owner: "adopt it in full").** Timing that depends on the CPU against the beam follows zelda3's model: the
oracle's logical frames (no lag frames) and a virtual beam, on both sides.

**Why.** The real cartridge's lag frames are overruns decided by margins of hundreds of cycles, and the CPU/beam
phase runs all the way from power-on. The engine has no clock to decide them, so a frame-exact comparison was
impossible without becoming a cycle-exact emulator.

**Consequences.** The logical oracle (`CT_ORACLE_LOGICAL=1`); the battle main loop re-derived as one iteration with
two waits; 127 checks re-pinned. Several hand-tuned "pacing" constants were removed, because they had only been
fitting the real cartridge's lag.

**Where.** CLAUDE.md, "The zelda3 model"; [disasm/notes/oracle_logical_frames.md](../disasm/notes/oracle_logical_frames.md).

## 2026-09-16 / 2026-09-18: The window wipe's curtain

**Decision (owner: "go with option 1").** The field's window wipe (`C3/01E4`, seeded by `C3/02DD`, which reads the beam
counters) was translated from the ROM and called each frame with a fixed beam taken from the cartridge's first call.

On 2026-09-18 the owner reported that the curtain "is turning square". Measurement showed that a fixed beam drives
the seed routine into a short cycle, while on the cartridge the horizontal counter differs on every call. The owner
first chose "build the clock", then "whichever you think best". The clock was measured: the phase depends on every
cycle since power-on and never resets, so an exact route means a cycle-exact emulator from power-on. **Decided: not
pursued.** The fixed beam stays, documented. The later rule (virtual beam, 2026-09-27) superseded the question.

**Where.** `src/xlat/wipe_c3.c`, `src/verify/seq_xlat.c` (native since 2026-10-17/18: `src/core/room/wipe.c`);
[disasm/notes/field_window_wipe.md](../disasm/notes/field_window_wipe.md), "The curtain turns SQUARE".

## 2026-09-14: Translate the clock-dependent stages

**Decision (owner: "translation plus vendored hardware").** The motorcycle race (`$C3` sequence entry 0) depends on the
CPU clock in two ways. Its bike frames land in VRAM 5 to 15 frames after decompression, by cycle count. Its opening
and closing transitions draw scanline edges from `C3/02DD`, which reads the beam counters mid-NMI. So the stage's
program is ported as C generated from the ROM's instructions (`tools/gen/xlat.py`), each instruction run through the
vendored CPU, DMA and PPU.

*Rejected:* an idiomatic port with cycle pricing (the RNG needs 4-cycle exactness after thousands of instructions),
and an idiomatic port that stops at the clock.

**Consequences.** Exact by construction, graded per instruction (`ct.exe --xlatcmp`). The same method later carried
the window wipe, the overworld window, the gate warp (2026-09-26, 880 of 880 frames equal to the cartridge) and the
HDMA table builder. All five became debt under the 2026-10-09 decision and were replaced by native C in 2026-10-17/18;
the translations stay in `ct.exe` as references ([ARCHITECTURE.md](ARCHITECTURE.md#translated-stages)).

**Where.** `src/seq_xlat.h`, `src/xlat/`;
[disasm/notes/sequence_table.md](../disasm/notes/sequence_table.md) sec. 11.

## 2026-06-12: The decompilation mandate

**Decision (owner).** "Nothing must be invented or inferred; everything must be based on canonical truths", and,
emphatically, "it doesn't matter what I want". Behaviour is derived only from the ROM's disassembly and the oracle's
measured state. Anything built without that confidence is undone and investigated until the mechanism is understood
in a way that scales, with no point fixes.

**Why.** A mechanism that is invented but plausible corrupts the re-implementation even when the screen looks right.
The owner's reports are treated as reliable pointers to where the truth is, never as the implementation.

**Where.** CLAUDE.md, "MANDATE: CANONICAL ENGINE, ZERO INVENTION"; [METHODOLOGY.md](METHODOLOGY.md#3-the-mandate-zero-invention).

## 2026-06-04: The approach

The project began as a re-implementation validated frame by frame against the ROM in an embedded LakeSnes core,
following zelda3. The first milestone was a deterministic, verifiable boot pipeline (`M0`), then the boot's
register and WRAM init ported and checked against the oracle (`M1`).

---

## Decisions waiting for the owner

The ones the roadmap names: the extra lines past a room's edge, the aspect list and the menus' layout
([ROADMAP.md](ROADMAP.md#the-picture-at-any-resolution-x13)), and a simpler model for the cycle prices (D6). The last one settled was the
scope of version 1.1 (2027-01-01, above).
