# What depends on the cycle prices (ROADMAP D6, measured 2026-12-12)

The port prices four kinds of stretch in CPU cycles to know how many frames they take: a location (or world) load
(`field_cost.c`, `lz.c`: `loadHold`), the reload after a menu (`ct_field_reload_cycles_slot1`: `menuReloadW`), the
menu's open (`menu_cost.c`: `menuShellS0`), a `$C3` stage's opening (`seqOpeningHold`) -- and it walks the sound
driver's listing to know how many frames a transfer parks its caller (`audio.c`, `lastFrames`). D6 asks which of these a
simpler model could replace. This note is the measurement the roadmap asks for first. **Nothing in the game was
changed**: the switch below is unset in every game and every check.

## 1. The method

`CT_COSTBIAS=<class>:<n>[,...]` (classes `load`, `reload`, `menu`, `stage`, `snd`) adds n frames to every stretch of
that class as the port finishes pricing it, and prints `costbias: <class> f<frame> <was> -> <is>`. `CT_COSTSIG=1`
prints, at each ANCHOR -- an event of the game: a location change's commit, a load, a battle's start, the run's end --
the play clock `$7E:0400-0403`, the field's random cursor `$7E:01F8`, and FNV-1a/32 of `$7E:2400-2CFF` (inventory, the
party's records, the purse) and of `$7F:0000-03FF` (the story's flags). Two runs whose lines differ only in the frame
number differ only in timing.

`python tools/cost_bias_cmp.py` runs each scenario unmoved and once per class and compares the anchors:

- **the attract from power-on** on an erased cartridge (`--boot`, 11400 frames: 24 location loads, 5 world loads, 3 fights, one
  `$C3` stage opening, 11 sound transfers that cost frames -- the three fights' sample sets among them; 43 anchors);
- **the X menu** on the field (scene 130, opened and closed) and **the shop** (scene 5, opened and closed), the drives of
  `tools/menu_shell_cmp.py` run 200 frames past the close.

## 2. The result

| class | scenario | stretches moved | anchors in order | clock | cursor | party | story | verdict |
|---|---|---|---|---|---|---|---|---|
| load +1 | attract | 29 | 43/43 | 0 | 0 | 0 | 0 | timing only: the last anchor is 30 frames later, nothing else moves |
| stage +1 | attract | 1 | 43/43 | 0 | 0 | 0 | 0 | timing only: three anchors a frame later, then the demo's own count takes the frame back |
| menu +1 | X menu, shop | 1 each | 1/1 | (1) | 0 | 0 | 0 | timing only |
| reload +1 | X menu, shop | 1 each | 1/1 | (1) | 0 | 0 | 0 | timing only |
| snd +1 | attract | 11 | 43/43 | 39 | 37 | 9 | 4 | **the game's state moves** |

(The `(1)` on the menu rows is the anchor, not the game: the run's end is a frame number, and a run whose NMI-off
stretch is a frame longer has ticked the clock once less by then.)

NEGATIVE_ROW

### 2.1 Loads, the reload, the menu's open, a stage's opening: a frame boundary and nothing else

All four are NMI-OFF stretches, and the NMI is what ticks the play clock (C2/85AE, field_f8_cursor_play_clock.md sec.
2). While one of them runs nothing of the game runs: no script, no clock, no draw from `$C0:FE00`. Its length decides how
many black (or held) frames the player sees and where the next frame of the game falls on the wall clock -- and that is
all: at every event after it the clock, the cursor, the party and the flags are the same bytes. Measured above; it is
also what the free sync mode has done to the load and the reload since it exists (`hostSyncFree()`: both holds at 0).

What does depend on their length is anything that reads the WALL clock: a pad tape recorded on the cartridge lands on
another frame of the game when a load is a frame short (field_load_cost.md, "The object pass's own work changes the game,
through the play clock": the tape, not the game), which is why the harness tapes snap a load to the cartridge's length
when the two are within three frames (`CT_LITTAPE` / `fieldClkTapeNext`), and the checks that grade the port's frames
against the cartridge's (section 3).

### 2.2 The sound transfer: the play clock, and through it the rolls

A transfer that parks its caller runs with the NMI ON, so the play clock ticks through it. A frame more on each
transfer leaves the clock a frame ahead at every later event (clock `0126` -> `0127` after the third, and so on,
cumulative); the next load's C0/0C70 seeds the cursor `$01F8` from the clock's frames byte (`1F` -> `20`, `30` -> `31`,
...), the scripts' op 0x7F draws from another place in `$C0:FE00`, and the game that follows is another one: the party
block differs after the first fight (anchors 12-20) and the flags block at three legs (the fair, 0E6's robots and the
leg after it). Each attract leg restores its own party, so the demo comes back together; a player's game would not.

This is the chain the owner's decision of 2026-11-07 names ("random rolls moved by a timing artefact are timing":
CLAUDE.md). So no behaviour the mandate binds depends on this price either -- but it is the one price of the three
whose error is not confined to the frames it miscounts: it re-rolls the rest of the game, and a comparison with the
cartridge downstream of it needs the harness's `CHAIN_CLOCK` to mean anything.

## 3. The checks that grade these prices

The quick tier run with the switch set (`CT_COSTBIAS=... python tools/regress.py --quick`): the checks that turn red are
the ones that pin the price against the cartridge's frames.

REGRESS_TABLE

## 4. What this allows (a reading, for the owner)

- **Loads, the reload, the menu's open, a stage's opening**: any model that gives a plausible length keeps the game. A
  simpler one costs only frame-exact agreement with the cartridge on the frames around the stretch (section 3's list)
  and the fit of pad tapes recorded on it (which the harness already repairs within three frames). The walks that feed
  them (`field_cost.c`, `menu_cost.c`, the load-cost half of `lz.c`) are the candidates to retire.
- **The sound transfer**: the price is what keeps the port's play clock, and so its rolls, on the cartridge's without
  help. A simpler model is allowed by the 2026-11-07 decision, at the cost of every downstream comparison needing the
  clock put back.

## 5. Not measured

- The world's menu (its stash C2/2E23 and its return are fixed counts in the world's loop, not a price this switch
  moves) and the title's file loader.
- The battle's own boot and exit prices (the switch moves the transfer's frames, not the boot's).
- A player's game beyond the attract: the playthrough harness's legs need the owner's captures.
- Biases beyond one frame either way.
