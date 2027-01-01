# P5 (typed storage): the survey before the first move

2026-12-23. A survey for the phase P5 of docs/DECOUPLING_PLAN.md, on main at 7afd67c1; no engine code changed. Four
readers, then a skeptic who recounted the facts and attacked the conclusion. Counts are from scripts run on that tree;
where a point was only read and not run, it says so.

**Answer: nothing written down today needs P5. Do not start it yet, and do not start it with the sound page.** The
condition of the plan's own row ("a subsystem's storage leaves the image only when an extension needs it") is not met.

What would meet it: an approved mod that needs a 65th object, a fourth party member, a room past 64 x 64 tiles, or rules
in finer coordinates than 1/16 pixel.

## 1. What each wanted extension needs

| extension | its own state today | is the 128 KB image in the way? |
|---|---|---|
| P6 packs on the field (#407, #409, #413, #414) | ids beside the OAM, on the frame's objects | No: the pack code reads no WRAM at all. Art past a frame's 16 x 16 units needs the object list above the OAM (P3) |
| P6 packs in fights | a tag per shipped OAM entry (class, combatant) | No: it needs sheet, frame and unit ids beside the fight's OAM, as the field has. Read, not tried |
| P6 tiles | none | No: it waits for metatile grids in the frame (P3) |
| #404, an object recoloured by a script | none | No: see below |
| #50, objects that pop (#417) | a state per scene row, a picture per object | No |
| #46, the margins | ct_wide.dat, CtFrameEdge | No: what is left is art and the margins' animated tiles |
| #51, extra lines and sides | sidePlay / tallPlay / sideShown, the extra lines' objects | No: these objects are drawn from their sheets, past the ROM's slots and rows |
| #69, frames between | motion.c's histories | No |
| #43, stages; #45, wide menus | the stage's picture record; none | No |
| P4, another sound backend | audio.c | No: `CtSoundCmdStaged` already hands a backend the command through `CtSoundPort` |

- **#404 is a picture matter.** The ROM keeps no "colours of an object": it has a record key (`$1400,X`) and a palette row
  owned while the object is latched, and each claim copies the record's 24 bytes again (C0/71CE-71D6). Typing the
  allocator adds nothing. What would fix it is a copy of the row as last shown, per object (64 x 32 bytes), beside
  `sidePlay`. The demo's 25 row releases show no recoloured object, but nobody checked that the demo has one.
- **64 objects are enough for the vanilla game, exactly.** Script 0x74 declares all 64; the next ones 61, 56 and 51.

## 2. The candidate looked at: the sound driver's page `$7E:1E00-$1FFF`

It was the natural first guess (P4's row says the mailbox waits for P5). It is two things under one address:

- **`$1E00-$1E03` and `$1E10`: shared with the game.** 175 write sites in 20 engine files outside audio.c, plus 3 for
  `$1E10`. The arguments are STICKY: many posters leave `$1E02` / `$1E03` as they are, and a song load rewrites both
  (C7/0A49, 0A51). A command passed by value would lose that.
- **The rest of `$1E04-$1FFF`: the driver's own.** Only bank C7 writes it on the cartridge (84,647 writes to the page watched:
  14,000 demo frames, two fights, the menu, the overworld), and only audio.c in the port (13 functions, 137 lines); two
  other files read `$1E05`.

| bytes | class |
|---|---|
| 1E00 / 1E01 / 1E02-03 | command, cleared on exit (C7/0194) / argument / arguments, sticky |
| 1E05 | state: E0 = idle, else the song being loaded |
| 1E10 / 1E11 | state: the effect set wanted / resident |
| 1E20-3F, 1E40-5F, 1E60-81 | state: the 16 resident samples' ids and sizes, the 17 ARAM starts |
| 1EF0, 1EF2, 1EF3 | state: echo delay, echo page, "effect set to be sent again" |
| 1EFC-FD | read by command 71 only (C7/0755), which no poster sends and the port does not have |
| 1F80-BF | **state, though it looks like scratch**: a load fills only its song's entries and sends all 64 bytes (C7/03EF), so an older song's tail reaches the ARAM. 299 of 457 images hold one |
| 1E0C-0F, 1E12-15, 1E1C-1F, 1E82-84, 1E86, 1F00-3F | scratch: written before read within one JSL |
| 1E0A, 1EF1, 1EF6-FB | written, never read |
| the rest | not used past the boot's clear; zero in every image |

- **No other mode uses the page.** The clears stop below it (the field's and the fight's at `$1DFF`, the menu's C2/94F7 one
  byte short). The nearest neighbour is the menu NMI's stack, at `$1DFD` and growing down.
- **One script writes into it by address:** location 0AC, script offset 02E9, `4A 10 1E 7E 01` (`$1E10` = 1), then `EA 28`.
  It is the only one of 489 field scripts (155,786 ops); the overworld's, the stages' and the fights' have none.
- **Scratch is not dead at a frame boundary.** Three images were caught inside a load (`$1E05` = 45), with the scratch
  live. The rule for this page is "within one JSL", not the plan's "in the same frame".

Why it is a poor first move: no extension gains by it; the image would stay the truth between calls, so no storage leaves
it and the work is P1's (names); one struct has to pass through 13 functions, the song loader and its pricing among
them; and it teaches little, for it has one owner, a closed bank and one poke, and the hard cases have none of that.

## 3. If it is done anyway: the smallest step and its proof

- First the plan's own table, `src/state_map.h` (it does not exist yet: no table in the tree gives a byte its class). One
  page of it is enough, and the codec is generated from it. A codec written by hand would be thrown away.
- `encode(decode(w)) == w` must encode onto a POISONED page and compare outside an explicit scratch list. Encoding onto the
  page it came from hides every dropped byte. A struct of the state bytes alone fails on 455 of 457 images, by scratch only.
- The images: 457 (396 `.state`, 61 `.lakewram`), 190 distinct pages; 193 of 200 recipes built here. The 78 public files
  are battery saves and hold no WRAM.
- Checks that should see a mistake (from their definitions; no fault was built): `audio-song-loader`,
  `audio-song-loader-defrag`, `audio-cmd-30-3f-macro-plays-song-0-15`, `snddrv-songs-direct`, `snddrv-lockstep-fuzz`, the
  mailbox checks, the 12 `leg-sound-*`, and `battle-defeat-exit-vs-oracle` for `$1E10`.
- **A gap today:** no check compares the resident tables `$1E20-$1E81` with the cartridge, so P4's row ("the oracle
  compares") says too much. Measured once, after a song load and 400 frames: the two sides differ in 5 bytes, all scratch.

## 4. The tracer

- **Not needed for this page.** Bank C7 is closed: all 1,287 instruction addresses reachable from C7/0000 and C7/0004 were
  walked, and every scratch byte is written before it is read.
- **Needed for any candidate outside a closed bank.** A cheaper test, poisoning the bytes and looking for a change, is not a
  proof: it changed nothing for `$1E40`, which is state.
- **Where it goes:** src/verify/ct_shadow.c already replaces the CPU's read and write callbacks. Tried on a private copy (key
  `src4:e4d4d21f`):

| edit | the oracle's source key |
|---|---|
| ct_shadow.c, harness_census.c, a one-line prototype in ct_shadow.h or audio.h, a header only audio.c includes, new FR_ names, a new CMake target | the same |
| main.c (under `#ifndef CT_ORACLE_ONLY` too), main_args.c, snes/cpu.c, a struct reached from audio.h or sound_port.h, a file added to ct_oracle's block | changes |

## 5. What the plan should say

- **P5:** condition not met, with the four triggers above.
- **P5's gate cannot hold as written.** Storage leaves the image to hold more than the image can, and such a state cannot
  come back from `encode()` whole. The gate can only cover states the vanilla game can hold; the plan must say
  where the rest is kept: F5/F9 writes a raw `CtScene` and the image, and the save file is the cartridge's 8 KB.
- **P4:** drop "stays until P5". What is left is routing: 20 `fieldSoundFlush` calls and 4 direct calls of the host
  (field_audioloop.c:133, field_scene.c:597, field_setup.c:620 and 623).
- **P2 comes first.** With the movers' branch (claude/happy-rubin-5icb6d, e1a2df8f) seven of `CtScene`'s copies are gone;
  `fx/fy` (the position) and `mode` (`$1100,X`) are left.

## 6. Found on the way

- **Frames between, a mod:** the fighters have no continuous place. `CtMotFit` skips keys of 2048 and up
  (motion.c:190) and a combatant's key is 0x30000 + c (battle_draw.c:1899), though docs/WIDESCREEN.md says the fight uses
  the fit. Read, not seen on the screen.
- disasm/notes/audio_driver_mode.md says `$1E10` has three writers; the script above is a fourth.
- src/core/sound_port.h says no engine writes the APU's ports. The race and title module does (unpacked from C3/1313, at
  `$7E:377E`, `$7E:4BD4` and `$7E:4BD9`).

## Not looked at

The demo and one song load are the only by-value comparisons of the sound tables; the defragmenter and driver mode 1
were not compared. #404 outside the demo. The states of the route's legs past the 78th. The 104 block moves with a register
operand are not excluded by reading, only unseen in the runs.
