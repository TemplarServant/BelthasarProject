# The self-declared marker pass (ROADMAP G3), 2026-12-12

Since 2026-12-23 [silent_gaps.md](silent_gaps.md) asks the other half: what the port passes over without saying so.

[port_completion_plan.md](port_completion_plan.md) sec. 0.1 asked for one pass over the comments in `src/` that call
something "not ported", "unported", "not modelled", "heuristic" or "an invention", each classed as **landed** (the comment
is stale), **really open**, or **not portable**. This is that pass over the whole tree (sec. 0.1a did `move.c` and
`main.c` on 2026-09-11).

The search: `grep -rniE "is an invention|NOT PORTED|unported|not modelled|not modeled|heuristic" src/` gives 231 hits.
75 of them are the word used as vocabulary, not as a claim: the `unported` flag of the battle AI's sweeps
(`c->unported`, `int* unported`), the shadow harness's `CT_SH_UNPORTED` and its tallies, the `timed-unported=` trace
field. That leaves 156 claims, classed below. "Checked" means the routine the comment names was looked for in the whole
tree (`grep` of its address) and, where something was found, read. No claim was re-derived from the ROM here.

## 1. Stale: the code already has it (12, the comments fixed)

| where | the comment said | what is true |
|---|---|---|
| `battle.c`, the RNG's header | the hit roll at C1/E9F0 is not ported ("always hit") | the physical to-hit roll is C1/DC64 (`battleHitCore` / `battleRollHit`); C1/E9F0 is the charm's draw inside C1/E9D5 ([battle_miss_evade.md](battle_miss_evade.md), headline) |
| `battle.c`, the charm at the span end | the attack-header staging ($AEE6 / $AE4D) is not ported, so the gate is unreachable | the staging is `battleStageAtkHeader` (C1/D5EF -> C1/EB0E); a tech's D2DE rolls the charm (`battleTechCharmE9D5`). The physical `battleD2DE` has no `D345` arm, and needs none: no header a physical stages sets bit 1 (`charm-arm-physical-headers-census`) |
| `battle_formula.c`, `battleStageBase` | E9B8's lookup of the target is not ported | it is `battleSelTargetE9B8` |
| `field.c`, the battle staging C0/038F | 039B, C0/2C41 and the EC60 waits are not ported | 039B's collision windows are staged below it (C0/0409, its tail, on the module's tick 1); C0/2C41 runs under the battle (`battleFieldScrollTick`); the EC60 waits' OBJ-queue flush is taken. Left as said: the `$0153` pulse |
| `field.c`, the treasure box | C0/1F87's `$0129` machine is not ported | it is ct_vm.c's message box machine; the text engine's field buffers are still the host's |
| `field.c`, the ending's stage | entry 10's picture is black | `CtEndingPicHas` is `CtEndingStageHas`: all four draw (`ending-ff2a-picture-native-vs-oracle` and its three siblings) |
| `menu.h`, `CtMenuFormSwap` | the field's PC reconcile after the menu (C0/597D) is not ported | field.c runs C0/1A03's reconcile (`CtSceneReconcileParty`) when `$2980-82` differ from `$0194-0196` |
| `title_intro.c` / `.h`, `ctSeqEntry` (3) | the other entries of `$7E:3043` are not ported | they have native stages of their own (seq_*.c), opened from the field's sequence call; ROADMAP G1a item (1) lists them |
| `boot.c` / `boot.h` (3) | the init from FD:C000 is not ported, the boot copies the oracle's WRAM | `CtBootRunFrame` is the harness's copy stub for main.c's boot self-test; the game's power-on and reset are native (field.c, ct_vm.c `memBoot`) |

[sequence_table.md](sequence_table.md) sec. 5 ("What is left") is stale the same way: every entry the story reaches is
native (ROADMAP G1a). Its table is kept as the record of 2026-10; G1a is the current word.

## 2. Guards: a refusal that says so (about 45, correct as written)

Code that meets a case it does not run and says so, rather than guess: the sequence interpreters' `seqscript: ... is
not ported` (seq_stage.c), `seqpic` / `gwarp` / `tbwindow` reads and writes outside the modelled registers (seq_pic.c,
seq_gwarp.c, host_text.c), the battle formula's `NOT PORTED -> 1` traces (battle_formula.c, five), the AI's flags for a
condition, resolver or turn handler it lacks (battle_ai.c), `areafx ... NOT PORTED -- the list kept`, the world pass's
catch-all for an object class it does not know (world.c `obRun`'s loop), `racestep: task ... is not ported` (main.c),
`seqstage` / `seqtimeline` / `overlay not ported: holding` (field.c), move.c's address guards (a long store or read
outside WRAM, an unknown class) and its trap on an opcode it lacks, audio.c's `-1` for a command with no handler. Each
is what the mandate asks for; what it refuses is listed in sec. 3 when the refusal can be met in play.

## 3. Really open (about 70)

Grouped by the item that owns them. Each was checked to be still absent.

- **Battle (B items).** ~~The charm's arm on a physical hit (`battleD2DE`, D345)~~ never taken: no header a physical stages sets `$AE4D` bit 1 (2026-12-12, `charm-arm-physical-headers-census`). C1/A4E0 after C1/ADA1 (battle_ai.c,
  main.c `a4e0`). Condition 0F and position sub-mode 08 (C1/2C02's path test, in no script), sub-mode 0D and the
  table's tail; turn handler 05 (C1/9B48) and the entries past C1/B88D's 23. A second header id (battle_formula.c).
  C1/E575's divides on a leftover `$2E` (taken as 0, traced). The weak / resist multipliers (no capture). An extra-effect
  routine of C1/FA61's table the port does not handle (traced, the damage kept). An enemy tech of another formula type (traced as 1). The weapon
  sheet of a PC physical (C1/432C -> C1/49FF -> `$CCF83F`, battle.c: reports FF). C1/B9FA-BA2A (the marked seats' FD/A8A5
  check). C1/C264's `CC:1BB5` group for an actor record with bit 6; the all-party items (Lapis); the item cursor's group
  rule. C1/356D's `JSL CD0009` on a victory whose last action ran a program. The builder's per-actor gates
  (C1/2047-2062). `STZ $A0FD` (the run-off). Track 4's arm of op A2 (C1/67E2-6880). The windup and play05 (battle.h,
  battle_internal.h: pinned per `$9877`). The enemy selector's `$987A-$9884` (battle_rom.h). The death-effect tail of
  a dead or hidden PC (battle.h).
- **Battle pictures (D7, #41; the open PRs #102-#106 work there).** battle_draw.c's non-GATO stance bake and Lucca's and
  Frog's attack, death and entrance poses, the within-pose sword arc; battle.c's claw-swipe tiles; ct_shadow.c's PC
  sprite group; the CD/0000 boot transition (field.c); the effect's VRAM outside `$7C00` (battle_effects.c).
- **The second VM (F11, #30; PR #94 works there).** move.c's C0/A26B / C0/A2CE, C0/E12A, leaves 8-9 (C2/8D63 / 8D6A),
  the subcommands `$96` / `$9F`, the open gate `$C7:061C`, and its traps; main.c's trap tallies. Left for F11.
- **Field.** The `$0153` pulse of the battle staging. C0/198E (the exchange screen's Y arm). The touch trigger's
  destination cell (C0/9C5C) and C0/9CA1's side state, which the host's exit records stand in for (collision.h). The
  Blackbird passages' Steam bits (a mod, field.c). The camera steps inside the non-rule return path. The colour ramp
  C0/4970 (ct_vm.c op 0x88) and its palette load. Objslot modes 6 / 7 (FD/E807 / E57C). scene.c's bits 6 / 7 of the
  prop planes. The caption plane's colour math. The text engine's field buffers (ct_vm.c, the box machine).
- **Menu (M items).** The config screen's icon grid (a baked RGBA table, D7-like); the menu sprite assembler C2/F657
  and its VRAM DMA 2F707; the other screens' builds behind C2/9C31; C2/A21F's gear redraw; A and the cursor on the
  ribbon's other sub-screens; C2/FF3E's `$1811`; the Tech screen's own panel window; `$0022-$0025` after C2/8ECC; the
  save's word +0x059E (shown nowhere); the New Game+ nodes and `$0D4C` (boot_loader.md); the loader's cheat arm E673.
- **World.** Op 3E's `$00` = 0 arm (C2/0A6A); op 4E's targets with no port (reported, sequence_table.md 9.17); the
  transition cell's `$027C = 4`, C2/250D, which is a halt (NMI off, a jump to itself) and is met by no cell
  ([ow_event_cells.md](ow_event_cells.md)): not portable as play, correctly refused.
- **Audio.** ~~Commands `$30-$3F` (C7/071D, a macro)~~ **ported 2026-12-12** (`audio-cmd-30-3f-macro-plays-song-0-15`).
  `$71` (C7/0755, an SFX bank) has no handler. The census of posters (audio_commands.md sec. 14) finds none for either:
  field op EC, the battle's C1/61A4, and every constant post were all counted. Only the world's op 4B and the `$C3` op 6
  scripts were not counted.
- **Input.** The joypad's `BIT $4212` wait (a timing artefact, not portable by the 2026-10-09 rule). ~~The field's
  L+R+Select+Start soft reset at C2/851B~~ **ported 2026-12-12** in the field, on the overworld and in a fight,
  2026-12-23 in the menus (their NMI's latch, C2/8420 -> C2/8473; nothing looks while their callers hold the NMI off)
  (`field-soft-reset-lrselstart-vs-cartridge`, tools/soft_reset_cmp.py; the sequence stages have theirs, seq_stage.c).
- **Tools only.** main.c's `--vmdiff` mover reads the collision asset, not the planes ops E4 / E5 move (the field does
  move them); main.c C1/D65C's `LDX #0003 / LDA #0B` in a sweep; `--checkowobj` does not spawn native-handler children; oam.c's
  model (for `--checkoam`) ignores C0/B701's refusal.

## 4. Not portable (by the rules, kept as notes)

The beam counters and the joypad's auto-read wait (the zelda3 model), the SPC handshake's cycle pricing (audio.c), and
"heuristic" where it names a test drive (ct_cpu_infra.c: a pathfinder becomes a fixed recipe), not engine code.

## 5. What next

The open list in sec. 3 is where G3 hands work on. The ones a player can meet were ~~the soft reset on the field~~ (ported 2026-12-12), the
~~physical charm arm~~ (2026-12-12: no physical carries `$AE4D` bit 1), and ~~the audio commands `$30-$3F` / `$71`~~ (2026-12-12: `$30-$3F`
ported, no poster of either found; audio_commands.md sec. 14).
