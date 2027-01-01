# The mutation audit of 2026-10-24

> A record of one audit; its numbers are those of 2026-10-24. The suite's current counts are in
> [TESTING_OVERVIEW.md](TESTING_OVERVIEW.md#current-numbers), and what is open today is under "Still open" below.

A check proves it grades something only through its mutations (`python tools/regress.py --mutate NAME`: apply the
edit, rebuild, the check must FAIL). This audit looked at how much of the suite that proof still covered, re-derived
what had drifted, and gave mutations to the checks that had none. Every mutation it added or changed was run: only the
ones `--mutate` KILLED are in `tools/regress_checks.json`.

## Before and after

| | before | after |
|---|---|---|
| checks | 954 | 945 (9 removed, below) |
| mutations | 2051 | 2198 |
| STALE mutations (their `find` gone from the source) | 226, in 160 checks | 0 |
| checks with no mutation | 188 | 18 |

365 mutations were proven: 201 re-targeted ones (of 223 tried: 70 by `tools/mutation_retarget.py`, 153 re-derived
from the code that does the same thing now), 162 new ones for 160 checks (of 172 tried), 2 more for the checks
fixed below and 8 for the checks whose first new mutation had survived (below).

## How they had drifted

- **A refactor moved the code.** The battle host's fields became WRAM macros (`h->pcDefer[k]` -> `BT_PCDEFER(h, k)`,
  `h->mvLiveY[seat]` -> `BT_LIVEY(h, seat)`), ROM reads went through `CtRomByte`, code moved between files
  (field.c -> battle.c). `tools/mutation_retarget.py` re-targets the mechanical cases: the same edit on the code that
  replaced the old text, only when the refactor's own token rewrites explain the whole difference.
- **Line endings.** 18 edits were recorded from a CRLF working copy; on an LF checkout (Linux, macOS, the CI, a cloud
  session) they read STALE and nowhere else. `--mutate` now fits a find to the file both ways.

## What was decided (the owner, 2026-10-24)

- **Removed: 22 mutations** that were STALE and, re-derived on today's code, survived or did not build -- neither form
  proved anything. Each check's notes name what was removed; eight checks are left with no mutation by it.
- **Removed: 8 checks** that graded the oracle against a formula written in the harness, or measured the oracle itself,
  and ran no code of the port (a port that differs from the formula passed them): field-camera-truce-inn,
  npc-move-integration, tile-prio-recompute, oam-stage1-assembly, velocity-trig-circle, wram-loadcensus-clearlist,
  wram-loadcensus-natural-door, oracle-button-grammar. They are in `excluded` with that reason.
- **Fixed: 3 checks that graded less than they said.**
  - field-battle-atb-no-double: its expect (`gatoHP=59 pcAtk=1`) was printed by the first attack's end too, so Crono
    attacking twice still passed. It now expects the state after the enemy's third attack (`gatoHP=59 pcAtk=1
    enAtk=3`); its mutation removes the turn latch and Crono does attack twice (GATO 59 -> 25, pcAtk=2): the old
    expect was still printed five times, the new one is not.
  - field-battle-victory-settle: anchored on `strike#6+161`, which the retimed fight had moved mid-fight. It is
    anchored on the moment itself now, `victory+19` (victoryHold 20, as first pinned); the shots at victory+1..+55
    differ from the held pose in Crono's and Marle's boxes and +72 on equal it, so +19 is a pose of the settle-in
    ladder. A second mutation plays the ladder at double speed.
  - field-battle-song-spotlight -> **field-battle-song-pose-and-notes**: its shot draws the combatants on black and
    never the arena, so the spotlight -- the arena's own colour math since 2026-10-07 -- was not in its hash. It is
    named for what it grades (the singer's pose and the notes); the spotlight is graded against the cartridge by
    battle-gato-song-spotlight-is-the-arena-colour-math-vs-rule-cartridge.
- **Fixed in the harness:** an anchored shot (`CT_BATTLESHOT_ON`) had its picture overwritten by the battle's
  post-resolve dump, which only stood aside for `CT_BATTLESHOT_AT`. The printed fnv the checks grade was right; the
  `.raw` a person opens was the resolve frame. It stands aside for both now.

## The mechanism is gone: 3 STALE mutations retired

Each check's notes say why (MUTATION RETIRED); the check keeps its other mutations.

- field-battle-enemy-death-sfx [0]: the 2-frame countdown it shortened is now a flag posted on its first pass.
- slot1-runner-battle-menu-vs-oracle [1]: the two events it swapped are frames apart now, so no order is left to swap.
- battle-jsl-audio-keeps-playing [1]: the per-piece take exists only on the reference SPC core, not on the native sound
  machine the check runs.

## The 9 whose new mutation survived, one by one

Each one's output was read under the edit. Eight were checks that no longer saw their mechanism; one guarded a
mechanism that is gone.

- **field-battle-ambush-generic-dissolve**: its anchor (`strike#…`) had drifted past the dissolve, so the shot showed
  the arena after it. Anchored on `act-end#1+18`, inside the dissolve; a mutation of the dither's threshold kills it.
- **field-battle-crit-beatB-dead-suppressed -> field-battle-crit-beatB-flash-hetake**: the premise was already refuted
  (disasm/notes/battle_crit_beatb_flash.md: the victim is alive at beat B and flashes), and the retimed fight had moved
  its fixed frame off the flash too. Renamed for what it grades and anchored on `pc-act#1+92`, the white frame; a
  mutation of op 0x69's colour record kills it.
- **field-battle-crit-flash2**: the same drift; anchored on `pc-act#1+91`, killed by the same op-0x69 mutation.
- **field-battle-gato-facing-right**: the first mutation edited a path the run never takes. A mutation of the facing the
  idle window is chosen by (C1/336A's published facing) kills it.
- **seq-pic-ending-vs-oracle**: the earlier mutations hit compositor paths the ending does not use; a mutation of the
  sprite palette field kills it.
- **audio-song-loader-defrag**: blind. It expected only a summary the loader prints whether or not it defragments. It
  expects the five loads' heap state (`firstFree` / `lastOcc`), the bytes moved and the heap invariant now; skipping
  the defragmentation kills it.
- **vmdiff-forest-battle-entry -> vmdiff-forest-idle-wanderers**: `--vmdiff` cannot hold a direction, so the ambush and
  its op-0xE7 seek it was named for are never reached (field-battle-forest-seek-glide grades the seek); and without
  `--withpos` it compared only each object's priority. With `--withpos` the wandering objects' positions are compared
  every frame, still clean against the cartridge, and swapping op 0x96's operands kills it.
- **rom-census-attract**: blind off Windows. src/assets/rom_census.c named the executable only through `GetModuleFileNameA`,
  so on Linux every census line ended in `?` and tools/rom_census.py, which counts only Belthasar's reads, dropped them
  all: the CI and the cloud sessions passed it whatever the run read. The name comes from `/proc/self/exe` there now
  (src/assets/lz.c's CT_LZ_MISSLOG and src/assets/romview.c's CT_ROMVIEW_MISSLOG had the same gap); disabling the LZ container makes
  the attract read 183 pages and fails it.
- **field-battle-cyclone-fx-not-replayed**: the mechanism it guarded is gone. It pinned a fix for a tech's effect being
  replayed from a stale `actTechId`; that id is read only on the PC paths now and nothing replays it, and even breaking
  the wipe the check's picture shows (CC/F06B) left its output identical. Removed (the owner): it is in `excluded`
  with that reason.

## Still open

On 2027-01-01, 33 of the suite's 1664 checks declare no mutation: the ten named in the next paragraph and
tables-pack-inside-assets-identical, field-battleloop-gato, battle-gato-death-skips-the-death-routine-no-sound,
battle-naga-ettes-walk-as-the-cartridge-through-their-turns, battle-flame-toss-band-vs-rule-cartridge,
field-savepoint-a-opens-the-save-screen-vs-rule-cartridge, field-organ-door-opens-live,
field-battle-hud-name-after-victory, attract-title-tick-with-its-pendulum-vs-cartridge,
battle-tech-life-revives-a-dead-ally-vs-rule-cartridge, battle-tech-life2-revives-a-dead-ally-vs-rule-cartridge,
audio-cmd-30-3f-71-poster-census, charm-arm-physical-headers-census, field-draw-list-rebuilds-the-oam-mirror-over-the-attract,
field-sprite-ids-in-a-fight, art-pack-in-fights, field-picture-an-item-is-not-the-swing-vs-cartridge,
seq-frames-between-entry4-in-the-port, seq-frames-between-entry7-in-the-port,
field-circle-window-from-its-intent-in-every-location, curtain-from-its-intent-in-every-location,
field-quad-window-from-its-intent-for-every-script and field-quad-window-from-its-intent-in-every-location.
No mutation is STALE: `python tools/mutation_retarget.py --cross-file` lists 0 (2027-01-01), and the check
every-mutation-names-one-place keeps it so.

What this audit left open (2026-10-24):

**No code of the port to mutate** (6): tables-datafree-headers-current, gen-shapes-match-generated,
inputs-come-from-recipes-or-sources and oracle-peekshots-equal-a-peek-per-frame grade a generated file, a manifest or a
tool against itself; field-worldtest-audio guards a NULL dereference (every break is the crash);
lockstep-forest-projections-clean's drive writes none of the four projections it compares. seq-gwarp-81/82/83-xlat-lockstep
and seq-gwarp-xlat-lockstep keep no mutation, as their notes intend.
