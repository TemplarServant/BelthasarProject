# Roadmap

What is left, grouped by area. Each open item says what it is, why it matters, where to start, and a rough size:

- **S**: hours to a day
- **M**: days
- **L**: weeks
- **XL**: a project of its own

The open items were checked against the tree on 2026-12-13. Most have a GitHub issue (the `#` after the item); the
issue carries the discussion, this page the current state. Each section ends with a list of its closed items: one line
each, with the dossier or the check that holds the measurement. The measurement history of an item lives in its dossier
in `disasm/notes/`, not here. Item numbers are for reference only, not priority.

Contents:

1. [The public release and what it left open](#1-the-public-release-and-what-it-left-open)
2. [Engine](#2-engine)
3. [Debt: emulation and bakes to retire](#3-debt-emulation-and-bakes-to-retire)
4. [Mods](#4-mods)
5. [Tooling and documentation](#5-tooling-and-documentation)
6. [What is not portable (the floor)](#6-what-is-not-portable-the-floor)

---

## 1. The public release and what it left open

**Version 1.0** is the main story played from New Game to "The End" with every graded leg the cartridge's (the owner,
2026-12-14; [DECISIONS.md](DECISIONS.md)). It was released on 2027-01-01. The side quests (G1) are coverage after it, not part of the
criterion.

**Version 1.1**, in the works, is the complete decoupling with the code put in order
([DECOUPLING_PLAN.md](DECOUPLING_PLAN.md#version-11-the-rest-of-it)), and the packs of songs, sound effects, texts and tech art (X15).

The public tree builds from the ROM alone (`python tools/setup.py --rom`), and every state a check reads is made by a
recipe (`python tools/fixtures.py make all`) or is a public save (`python tools/fetch_saves.py`).

### 1.1 Checks still on private captures (L)

**Done (2026-10-23).** No check reads a private capture: `tools/private_captures.json` is empty, and the check
`inputs-come-from-recipes-or-sources` (`tools/input_provenance.py`) fails on a check that reads a state file that is
neither a recipe's nor a public source's (`tools/third_party_saves.json`).

### 1.2 Smaller release leftovers (S each)

- **Long paths on Windows**: the build fails under a deep directory (MAX_PATH): measured 2026-12-16, a build tree of
  165 characters builds and one of 172 does not, and `tools/build.py` now stops past 165 with a plain message instead
  of the compiler's C1041/C1083. The path that breaks is CMake's own compiler check (its `TryCompile-*` `.pdb`), so
  object-path shortening does not help; only a build tree outside the repository would remove the constraint, and
  `CT_BUILD_DIR` takes one under it only (the tools read `build/`).

Closed: `saves/ct_window.bin` is the cartridge's BG1, without the old lift's 41 pixels (2026-12-16; the quick tier and 144 window/menu/message full-tier checks pass on it); the battle generators' real-time peeks (D7 retired all 15 `tools/gen/battle_*.py` captures, 2026-12-12..14: those tables come from the ROM or are graded against the cartridge; `battle_trig.py` reads the ROM only); the generated headers' comments name their generators in tools/gen/ and the recipes (2026-12-16; regenerated, code identical); every tracked Python script reads the ROM through `ctlib.rom.load()` (SHA-1 verified, a copier header stripped; 2026-12-16); macOS's folder chooser takes a folder with `ct_assets.dat` alone (2026-12-16, `src/platform/macos_paths.m`); the recipe step `["sram", <recipe>]` (2026-10-11); `--navworld`, retired (2026-10-11; the recipes
`ow_nav_downstairs` and `ow_nav_w0` replay its pad).

---

## 2. Engine

Known differences from the cartridge, and unported pieces. Under the 2026-10-09 decision
([DECISIONS.md](DECISIONS.md#2026-10-09-no-emulation-in-the-port)), a residual that is **timing only** (a frame or two,
from hardware speed, with no effect on what happens) is documented and left alone unless it changes the game.

### Player reports

One issue from players is open, #69 (X14 below). Closed (#67 and #68 on 2026-12-17, #70 on 2026-12-15):

- **#67**: the game freezes when Ayla uses Kiss (0.33.0, Linux). Not reproduced: run against the cartridge on 2026-12-11 (alone, and in
  Nizbel's fight with three members; also on a `ct_assets.dat` made by older versions): the cartridge's, no freeze.
- **#68**: a crash at Game Over (Linux). Not reproduced: a staged Game Over plays as on the cartridge; the reporter was asked to make
  the data again, since #70 came from an old `ct_assets.dat`.
- **#70**: garbled names in the level-up messages. Reproduced: a `ct_assets.dat` made by an older version read by a newer
  one. Fixed by the data's revision stamp (afb8308, in 0.35.0-preview: the launcher makes the data again when the stamp
  differs).

### Battle

No battle item is open. Closed:

- B1 and B2, enemy 07's hand-back one frame late and enemy B9's exit one frame early: closed as *timing* on 2026-12-11, and
  equal to the cartridge since 4bdb397f (2026-10-22), which took in both patches kept for them: the boot's post on C1/0000's
  frame (measured then to make 07 equal) and C7's dispatch priced by the command's path (traced on B9's exit). [battle_ai_interp.md](../disasm/notes/battle_ai_interp.md) sec. 25.3.
  The census of 2026-12-24 has 254 of 255 staged fights equal. The other is enemy 36, two frames late at the party's defeat:
  *timing*, [battle_exit_fade_poll.md](../disasm/notes/battle_exit_fade_poll.md) sec. 7.
- B3, the battle menu's picture: already the cartridge's (2026-12-11; [battle_hud_upload_pipeline.md](../disasm/notes/battle_hud_upload_pipeline.md), `battle-strip-upload-main-vs-oracle`).
- B4, unwritten battle WRAM: `$AD89` written where the ROM writes it (2026-12-11; `battle-work-bytes-vs-rule-cartridge`). Left: `C1/E8E2`'s miss stages `$AD89` as it stands, the port's slot takes 0.
- B5, the victory's celebration ladder (2026-10-13; [battle_end_ui_teardown.md](../disasm/notes/battle_end_ui_teardown.md) sec. 9, `battle-victory-teardown-frames-vs-oracle`). Left: the ladder's bytes are host state; the exit after the results runs 3 frames behind (CF/FBE5's `$A4`, not derived).
- B6, per-enemy renderers: GATO drawn by the generic renderer (2026-12-11, #18).
- B7, smaller picture items (2026-12-11; [battle_picture_lags.md](../disasm/notes/battle_picture_lags.md), `battle-picture-seq-gato-won-vs-cartridge`).
- B8, the enemy tech name box (2026-12-11; [battle_yakra.md](../disasm/notes/battle_yakra.md) sec. 4, `battle-enemy-name-box-idle-vs-rule-cartridge`).
- B9, the battle-menu items of 2026-10-01 (2026-12-11; [battle_menu_pass.md](../disasm/notes/battle_menu_pass.md) sec. 7).
- B10, status edge cases (2026-12-11; [battle_status_pipeline.md](../disasm/notes/battle_status_pipeline.md), `field-picture-close-status-loop-runs-with-the-wipe-vs-cartridge`).
- B11, the AI condition walk's `C1/0003` entries (2026-10-11; [battle_ai_interp.md](../disasm/notes/battle_ai_interp.md) sec. 19). Left: `0F` (`C1/2C02`'s path test), which no script uses.
- B12, the attract's 07D fight: a timing item under the rule (2026-10-18; `tools/attract_divergence.py --visit 07D`).
- B13, the status icons' palette from CGRAM (2026-10-11).
- B14, two generated headers with no reader, removed (2026-10-11).

### Field

| # | Item | Why it matters | Where to start | Size |
|---|---|---|---|---|
| F11 | **One VM, not two** (#30): **done 2026-12-23** (#432). Before it, the game ran `ct_vm.c`'s `step()`; the micro-execution sweep grades `move.c`'s `CtFieldRunnerOne`. Op families move into shared `CtVm...` bodies so that what is graded is what runs. Since 2026-12-22 all of the graded runner's opcodes (219 now) run one body on both sides (`tools/vm_shared_census.py --list`, check `vm-shared-census-ratchet`): the last sixteen, the movers (8F 92 94-99 9C-A1, the perpetual wrappers B5 / B6), moved into `CtVmMoverFamily` with 9A, which only the live VM had, once their C copies of the speed, the ticket, the velocity, the latch and the collision bytes were gone (phase P2, docs/DECOUPLING_PLAN.md). Show / hide / remove 90 / 91 / 7E and the cross-object 7C / 7D moved 2026-12-13 into `CtVmShowFamily` (the live VM mirrors `draw`; its init pass now writes $1A81 too, as C0/58ED's dispatch does). The placement ops 8B / 8C / 8D and the priority byte 8E moved the same day into `CtVmPlaceFamily` (the live VM mirrors its C position and `sprPrio` from the stored words; it now also writes $D9 / $DA as the ROM does). The one-byte state stores 08 / 09 (busy), 84 (solid), 87 (period) and E3 (control lock) followed into `CtVmObjByteFamily` (the live 87 now writes $D9 too). The camera scroll-to E7 joined `CtVmScrollFamily` (the live arm's extra `$1D01 = 0` is gone: C0/3E30 does not write it, and C0/91EC already clears it when a seek ends). The visit-count waits AD / B9 / BA / BC / BD followed into `CtVmWaitFamily`: the live VM now counts in $7F0A01,X itself, the C shadow `wait` is gone, and so are its zeroings at the regroup (C0/32C8), the battle return (C0/5B1F), the menu exit (C0/597D) and the location load -- only the wait handlers write $7F0A01 in the ROM, and the load's C0/58CA clear already covers it. The fade ChangeLocation E0 joined its locals twin E2 as `CtVmChangeLocFade` (the live arm now also writes $D9 / $DA and mirrors its C fields from $0112-$0116). The fade request F0 and its two waits F2 / F3 followed into `CtVmFadeFamily` (the live F0 now writes $D9, and its init-pass arm writes RAM even when no brightness mirror is asked for). The sound mailbox E8 / EA / EB / EC followed into `CtVmSoundFamily`, which takes the JSL $C7:0004 post as a hook (the graded runner's closed-gate model, the live VM's priced driver post); the live ops now also write the $C7 IP spill. The collision gate 0D ($1C80) and the snap byte 0E ($1C81) joined `CtVmObjByteFamily`. The census now reads the runner without its comments: one between C0/554B's case labels had left the facing ops 0F / 17 / 1B / 1D / A6 counted private although they already call `CtVmFacingFamily`. GetObjCoords 21 / 22 joined `CtVmObjQueryFamily` and the skip-unless-held 2D `CtVmPadBranchFamily` (live, 0x21 now reads the tile bytes $1801 / $1881 the ROM reads, not the C float position, for any offset; both write $D9 / $DB). Face-toward A8 / A9 moved into `CtVmFaceToFamily`: the live VM now takes the heading from C0/ABA2's port (`CtMoveDirAngle`) and the $F700 table instead of its own `mvAngle`, and writes the $F0-$F3 / $D9 staging. 4E / 4F / 65 / 66 (the blob copy, local = immediate, the flag page's set / clear) moved 2026-12-13 into `CtVmWramOpFamily`: the live VM now also writes the ROM's scratch ($01C1/C2, $01D9, $01DB) and reads C0:FF20 / FF28's masks (the same bits for a low nibble below 8). 5A / B8 (C0/6A12's storyline byte, C0/3557's string-table stage $012B-$012D) moved 2026-12-13 into `CtVmStageFamily`; step() keeps `tbTable`, the host's view of the B8 bytes. B1 / B2 (C0/353F / 3543, the plain yields) moved into `CtVmYieldFamily`; step()'s player-control park is AF / B0 alone. ED / EE (C0/3CBC / 3CC5, the APU mailbox polls) moved into `CtVmApuPollFamily`, which reads the port through a hook (the runner's `g_ctApuPort1/3`, the live VM's sound sink). D8 (C0/3A83, the battle request on $0117 / $0118 bit 0) moved into `CtVmBattleReqFamily`; step() clears `explore` on the issuing visit only. DD / DE (C0/3B1B / 3B45, the unconditional location change: $0100-$0104, $011E for DE) moved into `CtVmChangeLocNow`; the init pass now runs them too, as C0/58ED dispatches every op. C8 (C0/3757, the menu request) moved into `CtVmMenuReqFamily`: the live VM now keeps the ROM's rendezvous ($0125, $0117 / $0118 bit 6) instead of its own naming / shop / loader fields; `CtSceneNaming` / `CtSceneShop` / `CtSceneLoader` decode $0125 as C0/0CF2 does and the menu's return is C0/0D33-0D39. D9 / DA (C0/326C, the party's scatter onto the walk programs $7F3720-3760; C0/345A, the hand-back to the regroup program $7F3700) moved 2026-12-15 into `CtVmPartyWalkFamily`: the live VM publishes the party slots' $1C00 and, as a release starts, its $1180 from its C scheduler, and mirrors each release through the family's hooks (the pushed return slot, the parked IP, the ticket, the ring bookkeeping); the walk programs' destination bytes now come from the body's WRAM stores. BB / C1 / C2 and C0 / C3 / C4 (C0/3570, C0/3643 and their siblings, the text and decision boxes) moved 2026-12-15 into `CtVmTextFamily`: the live VM mirrors its box fields from the body's outcome (the request arm, the completion arm), and now writes the decision's $01D9, indexes its latch with $016E as X's high byte and parks for good on $012D = 0 (the ROM's fatal hang C0/2E1E). The object loaders 57 / 5C / 62 / 68 / 6A / 6C / 6D / 80 (the PCs), 81 / 82 (the NPCs) and 83 (a field enemy) moved 2026-12-15 into `CtVmLoaderFamily`: the live VM's own loader mirrors are gone (`vmLoaderOp` mirrors the C fields from the body's stores), the sprite heap's cursor moved to the ROM's $0171 (C0/58DA, D = $0100; the port had it at $0071), op 83's big-sprite arm runs `CtObjStageBig` in the graded body too (it trapped there), and op 83's decompression is priced into the load's black window as op 82's is. The PC controller AF / B0 (C0/2FFD / 3002) moved 2026-12-15 into `CtVmPlayerCtlFamily`: the followers' C0/A26B / A2CE (`CtVmFollowerStep`) run inside their own op on both sides (the live VM ran them after the visit in `ct_vm_follow.c`; the graded runner trapped on them), the lead's arm 3040-3054 is a hook (the live VM's host steps the lead), the ticket $1A01 is the body's and C0/AB06's count-down consumes it; --sweepops grades both ops, and its first run found the hold arm C0/9F6F writing through $6D instead of A26B's / A2CE's Y. The screen mode FF (C0/3FAF) moved 2026-12-15 into `CtVmScreenModeFamily`: the live VM now writes $01DF, its wipe handshake copy `ctWipeOp` is gone, the < $90 exit and 96's reboot are hooks, and 9F runs the C2 gate's leaf 8 (C2/8D63), which sets the title's fourth-option flag $30:7FE2 in the battery -- the setter save_write.md had left open. The scheduler's return 00 and calls 02-07 moved 2026-12-15 into `CtVmSchedFamily`: the live VM publishes its C scheduler ($1C00, the $7F0580 rows, $1180) around the body, and a 04/07 now waits as the ROM does, on its own byte with the latch $7F0980,X (the port's waitObj / callAddr model and the seed's bridge for it are gone). | Removes a whole class of "graded but not live" bugs. | [vm_two_implementations.md](../disasm/notes/vm_two_implementations.md), [live_vm_op_gaps.md](../disasm/notes/live_vm_op_gaps.md) | L |

Closed:

- F1, the location-load clock: *timing*, kept by the owner's decision (2026-12-10, #23; CLAUDE.md "No emulation", [DECISIONS.md](DECISIONS.md#2026-10-09-no-emulation-in-the-port)). A load may run one or two frames long; [field_load_cost.md](../disasm/notes/field_load_cost.md), [attract_leg_clock.md](../disasm/notes/attract_leg_clock.md) sec. 7.
- F2, location 0E6's Robo idle (2026-10-18; [party_follower_ring.md](../disasm/notes/party_follower_ring.md), `attract-0e6-robo-idle-on-the-b0s-dispatch-vs-rule-cartridge`).
- F3, location 120's text box on the stairs (2026-10-18; [field_tick.md](../disasm/notes/field_tick.md)).
- F4, the attract audit from boot: one event left, a frame of loc 0AD's fight-exit upload, the 2026-11-07 timing class (2026-12-12; [battle_end.md](../disasm/notes/battle_end.md), `attract-audit-from-boot-one-timing-event-vs-rule-cartridge`).
- F5, the Y menu with no box open: the party exchange (2026-10-14; [menu2_form_screen.md](../disasm/notes/menu2_form_screen.md) 2.14). Left: scene 7's Y-reacting box is 3 frames late.
- F6, op `FF 96` graded on Magus's lost fight (2026-12-12; `field-op-ff96-reboot-vs-cartridge`). Left: why a cold `--scene 172` seed stops on `AB 0C`.
- F7, the lead's d-pad from `$00F9` (2026-12-12; [field_dash_run.md](../disasm/notes/field_dash_run.md), `field-dash-run-vs-logical-oracle`).
- F8, the textbox counters: `tbAnim` is a view of `$0127` (2026-12-12; [textbox.md](../disasm/notes/textbox.md)).
- F9, the lead's plane from `$0155` alone (2026-12-12; [field_plane_0155.md](../disasm/notes/field_plane_0155.md)).
- F10, per-unit priority's unchecked cases (2026-12-12; [field_obj_unit_priority.md](../disasm/notes/field_obj_unit_priority.md)).
- F12, the OAM ratchet: the lockstep harness's residue, not the game's (2026-12-12; `vmdiff-oam-lockstep`, `field-oam-party-walk-game-vs-cartridge`).
- F13, the cathedral's hidden door: not reproduced on a recipe (2026-12-12; [manoria_cathedral.md](../disasm/notes/manoria_cathedral.md), `field-picture-cathedral-hidden-door-vs-cartridge`).
- F14, location 049's chest walk (2026-10-18; [field_caption_plane.md](../disasm/notes/field_caption_plane.md)).
- F15, location 434's decision box, on the recipe twin (2026-10-22; `lockstep-decision-box-s434-clean`). Left: `CT_FIELDLOCK`'s in-process oracle has no rule alignment.
- F16, the cathedral's frog: not a port bug (2026-10-11; `vmdiff-manoria-frog`).
- F17, location 468's stairs: *timing*, closed with F1 (2026-12-10, #33).
- F18, the attract's entry 3 stage (2026-10-18; `attract-entry3-stage-every-frame-under-the-rule`).
- F19, `C0/21E1`'s field window effects: every entry ported and checked (2026-12-12; [field_iris_window.md](../disasm/notes/field_iris_window.md) sec. 10).

### Menus and saving

No menu item is open. Closed:

- M1, saving: the overwrite prompt and the `$299C` increment (2026-10-11; [save_write.md](../disasm/notes/save_write.md), `menu-save-overwrite-prompt-frames-vs-oracle`).
- M2, equip changes, config toggles, dual and triple techs (2026-12-12; [battle_dual_triple_techs.md](../disasm/notes/battle_dual_triple_techs.md), `battle-triple-techs-vs-rule-cartridge`, `battle-dual-edges-vs-rule-cartridge`).

### Story coverage

| # | Item | Why it matters | Where to start | Size |
|---|---|---|---|---|
| G1 | **Grade more of the story** (#36). One route is graded leg by leg, New Game to "The End" (legs 00-160), with side-quest branches: on the cartridge's clock 223 of 223 legs and branches are the cartridge's (`playthrough-legs-on-the-cartridges-clock`), on the port's own clock 189 of 223 (`playthrough-legs-vs-rule-cartridge`; the others are the SPC lattice's timing class). The first side quest, Ozzie's Fort, is played to its end (branches 137b-137e, and 155b-155g with the route's last party). Fiona's Villa is played to its end too (branches 137f-137l: the Sunken Desert, Retinite, Robo's 400 years, Lucca's red gate with Lara saved; the same stretch is graded on a second party too (137i_retinite / 137j_robo_stays_with_fiona / 137k_robo_400_years: Magus's Ice 2 on Retinite's halves); 137j found the world loader's flag block copied after its palettes -- the working Robo in the wrong colours -- and a touch dropped inside an exit's fade; 137h found the ambush's op 4B writing the conveyor momentum `$1D2A` in the scene's WRAM, which the port's collision image did not take). The lost final battle reaches the Day of Lavos (loc 1DC) through world 1F7's op 05, derived and graded on the cartridge's spans (2026-12-17, `lavos-lost-final-battle-reaches-1dc-in-the-port`). **Done:** the Geno Dome to its end (branches 137m: the entrance console opens the door only with Robo in front; 137n: the conveyor's five fights to 0FA, which found a five-victim spell's lost fifth pose and a conveyor step on the load's last frame; 137o: the station's charge, the first power door and room 101's two chests; 137p: the Laser Guards, the three switches and the first doll, which found an enemy turn with no target acting on a re-drawn PC; 137q: the elevators through 10C, 080 and 10B to the hall's top, the conveyor's switch, the gate, the wall pod, and a charge run up the reversed conveyor to the third power door; 137r: the chests behind that door and in 102 after the Proto 4s, the Magic Tab on the hall's hidden way, 10C's west wing and its robots' fights; 137s: the robot escorted to the other robot, the Vigil Hat and the second doll; 137t: the Lapis in 10C and Atropos XR, Robo alone, her Ribbon; 137u: the laser switch, the MegaElixir, the Magic Tab, 15000 G, the Full Ether and the two dolls on their pods; 137v: the Mother Brain, the Terra Arm and the Crisis Arm, and the way out to 2300 A.D.); the Sun Stone to its end (branches 137w: the Sun Palace and the Son of Sun, which found the menu after a party exchange taking the exchange's song again and every overworld menu moving the map on; 137x: the Moon Stone left in 65,000,000 B.C. and gone in 1000 A.D.; 137y: the Jerky, and the elder of Porre gives the stone back; 137z: the Sun Stone in 2300 A.D., the WonderShot and the Sun Shades); the Rainbow Shell to its end (branches 137aa: Toma's grave; 137ab and 137ac: the Giant's Claw and the Rust Tyrano; 137ad: the King of 600 A.D. and the trial's first sitting; 137ae: the castle's treasury and basement, the Prism Shard; 137af: Yakra XIII; 137ag: Melchior's Prism Dress, Prism Specs and Rainbow, and the true Chancellor); the Northern Ruins with Frog to their end (branches 137ba: Choras's tools; 137bb: the west wing's Sentries; 137bc: the stairs mended, Cyrus's ghost and the Masamune; 137bd: the broken east wing's three fights; 137be: the wing repaired, the fights of 045 and 046, the pendant's three boxes left to grow; 137bf: 1000 A.D., the three grown items, two chests and two tabs; 137bg: 600 A.D. again, the three plain items). the Black Omen from its halls to Queen Zeal with the route's last party (branches 155h-155o). **Open:** the other side quests, other parties and endings; and from G1a: (b) a `$C3` entry with no native machine still holds (`overlay not ported: holding`, `src/app/field_flow.c`): no entry the story reaches is left, the arm is not graded on the others; (c) the reserve exchange's one-frame transient at moves and its fades a step apart ([menu2_form_screen.md](../disasm/notes/menu2_form_screen.md) 2.14); (d) 65,000,000 B.C.'s world-map label is not graded on a picture ([ow_world_map.md](../disasm/notes/ow_world_map.md) sec. 6). | The goal is a game that plays start to finish. | Extend the route ([TESTING.md](TESTING.md), `tools/playthrough.py`); each leg's verdict is in [playthrough_leg_ledger.md](../disasm/notes/playthrough_leg_ledger.md) | XL |

Closed:

- G1a, what stopped a playthrough (the census of 2026-10-14): closed 2026-12-12 (#37), its leftovers moved to G1.
- G2, the scenarios blocked on captures: all six reached by recipes or public saves and graded (2026-12-12, #38; [port_completion_plan.md](../disasm/notes/port_completion_plan.md) sec. 3).
- G3, the self-declared marker pass over `src/` (2026-12-12, #39; [marker_census.md](../disasm/notes/marker_census.md)): the claims still open are listed there by the item that owns them. What the port passes over in silence was counted on 2026-12-23 ([silent_gaps.md](../disasm/notes/silent_gaps.md); check `silent-gaps-none-new`).

---

## 3. Debt: emulation and bakes to retire

The 2026-10-09 decision: nothing in the port should be emulation, and simpler mechanisms are preferred where they
keep the behaviour. Ask the owner before a large rewrite. Since 2026-10-18 `Belthasar` runs no emulated hardware
(D1-D5); what is left here is simplification, baked data and structure.

| # | Item | Why it matters | Where to start | Size |
|---|---|---|---|---|
| D6 | **Cycle pricing** (#40) of loads, the menu open and the sound transfer (`src/core/room/field_cost.c`, `src/core/menu/menu_cost.c`, the listing walk in `src/audio/audio.c`). Measured 2026-12-12 ([cost_price_dependence.md](../disasm/notes/cost_price_dependence.md), `tools/cost_bias_cmp.py`): a frame more or less on a load, the reload, the menu's open or a stage's opening moves frames and nothing else; a frame on a sound transfer moves the play clock and, through C0/0C70's seed, the rolls -- the 2026-11-07 timing class, but the one price whose error does not stay local. The choice of a simpler model is the owner's. | Simplification the owner asked for. | [cost_price_dependence.md](../disasm/notes/cost_price_dependence.md), [field_load_cost.md](../disasm/notes/field_load_cost.md) | M to L |
| D8 | **Split the monoliths** (#42). Behaviour-preserving steps, one PR each. Today: `src/app/field.c` ~3,770 lines (the treasure chests moved to `src/core/room/treasure.c`, the iris and colour windows and the box's HDMA rows to `src/app/field_window.c`, the menus' sound posts to `src/core/menu/menu_sfx.c`, the caption plane to `src/app/field_caption.c`, the window's picture from the ROM to `src/app/field_winrom.c` the collision to `src/core/room/lead_collide.c` and the sprite animation and OAM draw to `src/app/field_sprite.c` and the tile DMAs and tilemap uploads to `src/app/field_tilecopy.c` the location load to `src/app/field_load.c` and the field's side of a fight to `src/core/battle/fight_entry.c` and `src/core/battle/fight_return.c` (the host's part, CT_BATTLESHOT_AT with it, in `src/app/field_battle.c`) and the controller to `src/app/field_pad.c`, the pad latch to `src/core/room/pad_latch.c` the lockstep oracle and state files to `src/verify/field_lockstep.c` and the X menu's phase 2 (shell frame, screen draw, input and its per-screen arms) to `src/app/field_menu.c`, with `FieldMain` in `src/app/field_main.h`, and main()'s setup (option loop, asset and table reads, seeds, audio, window, `fieldStateInit`, probe modes) to `src/app/field_setup.c`, and the test drives' frame-loop blocks (--battletest end, --menutest frame, sprite test, WRAM render, overworld bootstrap) to `src/app/field_tests.c`, and the loop's blocks around the X menu (open, close, pending outcome, walk script, the menu's frame) to `src/app/field_menuloop.c`, and the world branch (`fieldWorldFrame`, `fieldWorldPassFrame`) to `src/app/field_worldloop.c`, and the frame's sound block (`fieldAudioFrame`) to `src/app/field_audioloop.c`, and the picture past the view (the widescreen's and the taller picture's map wrap, masks, Steam art past the edge, `fieldPastEdge`) to `src/app/field_wide.c`, and the fight's picture (`fieldBattleCompose`) to `src/app/field_bcompose.c`, and the taller picture's bands and the widescreen's sides (`fieldTallRows`, `fieldWideSides`) to `src/app/field_tall.c`, and the loop's last blocks (a fight's frame and drift, the text reveal, the picture, the gate warp, the play script, the debug keys, the selftest's end, a $C3 stage's frame) to `src/app/field_frameloop.c`, the flow blocks (the menu's X press, a text box's open, the wide latch, a resume's end, the door, the move, the transfer consumer, the fades, a $C3 sequence's steps, the menu phase) to `src/app/field_flow.c`, the last loop blocks (the sprites' order and gather, a location change, the event poll, the decision and walk pipe, the fight's and the field's NMI frames) to `src/app/field_nmi.c`, the sound hooks (the location song's post, the sound posts and their SPC time, the tapes, the race's sound) to `src/app/field_sound.c`, the scene state helpers (a stage's picture, the entry's tilemap fill) to `src/app/field_scene.c`, the VRAM image and its known words to `src/core/room/vram_image.c`, the palettes, the door list and the map header's stage to `src/core/room/room_map.c`, the process state and small host helpers (the $7E image, the SRAM, the title's sound mailbox, the X-menu snapshot, the window wipe, the wide picture's assembly) to `src/app/field_state.c`, the small loop blocks (the lockstep oracle's frame, a talk, the arena, the animation tick, the BG windows, the load's posts, the loader, the choice box, the fight's HUD, a stage end's reboot) to `src/app/field_frames.c` and the menu's tilemap-buffer model to `src/core/menu/menu_tilebuf.c`, 2026-12-14; `field_host.h` declares the host state they share), of which `main()` is ~1,980 (its locals are one struct, `FieldMain`, and most of its frame loop's blocks are functions; its option loop is `fieldParseArgs`, the --battletest capture `fieldBattleTestSetup`, the start's story flags `fieldStoryFlagsSetup`, the asset reads `fieldLoadUiAssets` / `fieldLoadNamingAssets` the ROM set-up `fieldLoadRomTables` and the seeds `fieldSeedFromLoadWram` / `fieldSeedFromBattleWram` / `fieldRestoreLoadState`, the fresh entry `fieldFreshEntry`, the audio `fieldAudioOpen`, the window `fieldWindowOpen` and the frame loop's starting state `fieldStateInit` (its power-on sound start `fieldPowerOnAudio`, its world-capture start `fieldWorldCaptureStart`); main()'s last locals are FieldMain members; the frame loop's menu block is `fieldMenuPhaseFrame`, its location-change fades `fieldFadeFrame`, its $C3 sequence `fieldSequenceFrame`, the door machine `fieldDoorFrame`, the player's movement chain `fieldMoveFrame` the $0117 transfer consumer `fieldTransferConsumer`, the menu's X press `fieldMenuOpenInput`, a new box's layout `fieldTextboxOpenFrame`, the widescreen's off-view latch `fieldWideLatchFrame` the menu return's end `fieldResumeEnd`, the load's sound posts `fieldLoadPostsWalked` / `fieldLoadPostsFrame`, the loader's arm `fieldLoaderFrame`, the BG3 caption plane `fieldBg3PlaneFill` / `fieldBg3PlaneDraw`, the text and choice box `fieldTextBoxDraw`, the battle HUD `fieldBattleHudFrame`, the --battletest shot `fieldBattleTestShot` a finished stage's reboot `fieldStageEndReboot`, the window pictures `fieldBgWindowFrame` / `fieldBg3WindowFrame`, the arena's scroll `fieldArenaScrollFrame`, the cold reset `fieldColdResetFrame` the state round trip `fieldStateRoundTrip`, a stage's title `fieldStageTitleFrame`, the frame legs `fieldFrameLegsFrame`, the anim tick `fieldAnimTickFrame`, the arena's split rows `fieldArenaApartFrame`, the talk scan `fieldTalkFrame` and the lockstep oracle `fieldLockOracleFrame`; the loop's own statics are file-scope; the menu block's phase 2 is `fieldMenuShellFrame` (its draw of the open screen `fieldMenuScreenDraw`) and its input `fieldMenuInput`, whose per-screen arms are `fieldMenuScreenInput` -> `fieldMenuEquipInput` (its char-select, Tech list, Tech target and gear-slot arms `fieldMenuEquipCharSelect` / `fieldMenuTechList` / `fieldMenuTechTarget` / `fieldMenuEquipSlotSelect`) / `fieldMenuItemInput` / `fieldMenuSaveInput`; the world branch's pass is `fieldWorldPassFrame`); `src/verify/main.c` ~400 (its harness modes moved to `src/verify/harness_*.c`, the asset directory and the VM's run, demo and lockstep diff (--assetinfo, --vm, --vmdemo, --vmdiff) to `src/verify/harness_vm.c`, the location load's write census (--loadcensus) and the shadow check (--shadow) to `src/verify/harness_census.c`, the oracle dumps and state modes (--dumpcgram, --dumpfb, --dumpvram, --dumpflags, --dumpoam, --findoam, --savestate, --loadstate, --portcheck, --bootcheck) to `src/verify/harness_dumps.c`, --serve / --peek / --hdma to `src/verify/harness_serve.c`, the packed field's demo and the asset modes (--datfield, --field, --scene, --datverify, --textdump, --lztest, --sheetcheck, --lzpack, --lzassets, --tabassets) to `src/verify/harness_assets.c`, the port-run checks (--checkstage1 ... --portrun, --verifyframe) to `src/verify/harness_portrun.c`, the oracle probes --read / --monitor / --followscene / --followvm / --teleport to `src/verify/harness_probe.c`, the sound harness (--audiotest, --songload, the mixer and driver fuzzers) to `src/verify/harness_audio.c`; main()'s 224 option locals are one struct, `MainArgs`, and its option loop `mainParseArgs`, both in `src/verify/main_args.c`; in `src/verify/harness_sweep_act.c`, --sweepops' 1,200-line per-case seeding is `sweepOpsSeedCase`); `src/core/battle/battle.c` ~6,490; `src/core/battle/battle_script.c`'s battleAscTick runs each track through `battleAscTrack`, and each op visit is `battleAscOp`; battle.c's battleTickBody hands the iteration after the dead-flag sweep to `battleIterAfterSweep` (its `goto` is a call); `src/core/room/ct_vm.c` ~3,090 (its private model -- the WRAM image `Mem` and its accessors, the scheduler slot, `struct CtScene` -- in `src/core/room/ct_vm_priv.h`, shared by the `ct_vm*.c` files; the window effects (the wipe, the iris, the colour-window and fixed circles, the quad window) in `src/core/room/ct_vm_window.c`, the party followers' velocity ring in `src/core/room/ct_vm_follow.c`, the field camera and the layers' scroll in `src/core/room/ct_vm_camera.c`, the WRAM bridge of the lockstep differential (--vmdiff) and the write-mask compare in `src/verify/ct_vm_bridge.c`, the textbox unpark (the box machine's own $0129) in `src/core/room/ct_vm_textbox.c`, the OBJ palette allocator and the object loaders' WRAM mirrors in `src/core/room/ct_vm_objload.c`, the WRAM image's life (cold init, the load's clears, CT_WATCH, the CtWram API, the opened-door list) in `src/core/room/ct_vm_wram.c`, the movers (C0/4E73-5215, the C0/ABA2 angle, the C0/ACFD step), the object-solid test C0/5B95 and the move ops in `src/core/room/ct_vm_mover.c`, the frame's services around the tick (the box machine C0/1F87, the $0117 bit 5 copy service, C0/21E1's entry 0C, the exit commit) in `src/core/room/ct_vm_frame.c`; `tools/vm_shared_census.py` reads all the `ct_vm*.c` files as the live VM); `src/verify/harness_sweep_field.c` ~1,930 (--sweepact and --sweepops in `src/verify/harness_sweep_act.c`); `src/verify/harness_sweep_battle.c` ~2,330 (the battle logic sweeps --sweepaitarget ... --sweepdeadflagpc in `src/verify/harness_sweep_battle_ai.c`); `src/core/world/world.c` ~2,330 (boarding and leaving a vehicle in `src/core/world/world_vehicle.c`, the Epoch on the overworld map in `src/core/world/world_epoch.c`, vehicle B, the Dactyls, in `src/core/world/world_dactyl.c`, the world map, the time gauge and the ambient frame in `src/core/world/world_map.c`, with `src/core/world/world_epoch.h` as the world files' private header); `src/core/menu/menu.c` ~1,820 (the Equip/Status screen, its gear list and the gear panel's slides in `src/core/menu/menu_equip.c`; the Tech screen in `src/core/menu/menu_tech.c`; the Form screen and the exchange with reserves in `src/core/menu/menu_form.c`; the shop, menu mode 2 screen $0C, in `src/core/menu/menu_shop.c`; the load screen, menu mode 0 screen $0E, in `src/core/menu/menu_load.c`; the Config screen and its toggle machine in `src/core/menu/menu_config.c`; the save screen's write, the slot load, the new-game wipes and the boot SRAM scan in `src/core/menu/menu_save.c`; what they share with `menu.c` in `src/core/menu/menu_priv.h`). | Readability for contributors. | [structure_audit.md](../disasm/notes/structure_audit.md) | M per step |
| D9 | **Decouple the engine from the SNES** (owner, 2026-12-15: before 1.0, to P6, the UI as widgets). Ports and adapters: the state behind one address map (the bus for the ROM's scripts, the codec for the oracle and the saves), one `Frame` per tick cut before the OAM / tilemap / HDMA lowering with one pixel-identical reference backend, the sound at the `JSL C7/0004` mailbox. Phases P0-P6, each one gated on the vanilla game byte-identical. Today (2027-01-01): what 1.0 asked of it is in; the rest is version 1.1's thirteen steps, 1 to 9 done: the released program holds no emulator, and the frame loop reads phase by phase. The ratchet (`tools/layer_check.py`, check `layer-check-ratchet`) counts no rule crossing and 822 raw WRAM offsets outside the verify layer; neither may rise. | Mods once instead of once per compositor; the base for HD / HD-2D remakes; the end of the field VM's two copies of one truth. | [DECOUPLING_PLAN.md](DECOUPLING_PLAN.md) | XL |

Closed:

- D1, the SPC700 and DSP: the sound program in C, its PCM identical (2026-10-18; [audio_spc_driver.md](../disasm/notes/audio_spc_driver.md), [audio_mixer.md](../disasm/notes/audio_mixer.md), `snd-machine-pcm-attract`).
- D2, the `$C3` sequence stages, native logic and pictures (2026-10-17/18; [seq_picture.md](../disasm/notes/seq_picture.md), [sequence_table.md](../disasm/notes/sequence_table.md) sec. 11).
- D3, the window wipe and the overworld window (2026-10-18; [field_window_wipe.md](../disasm/notes/field_window_wipe.md), `wipe-native-every-call-vs-cartridge`).
- D4, the gate warp (2026-10-18; [gate_warp_fd_family.md](../disasm/notes/gate_warp_fd_family.md), `seq-gwarp-80-native-vs-oracle`).
- D5, the HDMA table builder `FD/C2C1` (2026-10-18; [field_hdma_tables.md](../disasm/notes/field_hdma_tables.md), `field-hdma-builder-native-vs-cartridge-census`).
- D7, the baked battle tables (#41): every table captured from the oracle for the fights is retired or made from the ROM -- the poses through the animation engine, `ct_charbase.h` from `$CC:0000` with C2/916E's pass, the battle-mode selector drawn by the menu engine, the popup's glyphs, colours, flash and life, and the death dissolve's dither as CD/010A clears it (2026-12-14; [battle_anim_engine.md](../disasm/notes/battle_anim_engine.md), [battle_actionfx.md](../disasm/notes/battle_actionfx.md), [battle_dissolve.md](../disasm/notes/battle_dissolve.md), [battle_atbmode.md](../disasm/notes/battle_atbmode.md)).

The translated stages in `src/xlat/` and the vendored SPC700 stay only as references (`ct.exe --xlatcmp`, `--hdmafuzz`,
`CT_AUDIO_SPC=ref`).

---

## 4. Mods

Mods are outside the ROM mandate but must leave the vanilla game byte-identical when off, and each says in its overlay
tooltip what it changes.

| # | Item | State | Where to start | Size |
|---|---|---|---|---|
| X1 | **Frames between for the sequence stages** (#43). | First step in (2026-12-12): `CtSeqPicBetween` redraws a frame part of the way from the frame before (scroll, mode 7, windows, sprites that kept their entry), in whole pixels, on frames the drawer reproduces byte for byte (`CT_SEQBETWEENCHECK=1`). Since 2026-12-14 the places are finer than a pixel at the internal resolution (`CtSeqPicBetweenK`: the layers' scroll and the sprites in 1 / k of a pixel; mode 7's centre and scroll in 1/256 of a step, at any scale; mode 7 not drawn finer than the screen's pixels, the windows whole), pinned by the 4x line of `seq-frames-between-attract-race-and-panorama-redraw-the-frame`. Since 2026-12-23 the stages with their own art past the edge too (entry 3 with the scene adjustments, entry 6 in any widescreen: `tools/seq_between_art.py`, `seq-frames-between-entry3-with-its-art-past-the-edge`, `seq-frames-between-entry6-with-its-art-past-the-edge`). **Open:** the same with the Steam margins, not measured (it needs the player's own `ct_wide.dat`); of the stages the checks reach only entry 6 changes the fixed colour from one frame to the next, on one frame (`seqbetween fixed colour: 1`; 0 on the gate warp, the race and panorama, entry 3, the ending's chain, and since 2026-12-15 entries 4 and 7 on the Jackie saves' recipes: `seq-frames-between-entry4-in-the-port`, `seq-frames-between-entry7-in-the-port`), though it is drawn part of the way since 2026-12-15 (COLDATA's channels finer than a step, proved on a picture of its own: `ct.exe --seqbetweenfix`, `seq-frames-between-fixed-colour-part-of-the-way`; the brightness since 2026-12-14, `seq-frames-between-entry3-fades-in-between`); not seen at speed on a 120 Hz display. | `CtSeqPicBetween` in `src/render/seq_pic.c`, `hostSeqFrame` in `src/app/field.c` | M |
| X3 | **Menus, shops, the naming and load screens** are pillarboxed in widescreen (#45). | By design so far; a wide layout is a design question. | `src/core/menu/menu.c`, `hostFitWidth` in `src/app/host_screen.c` | M |
| X4 | **Rooms no wider than 256 pixels** (#46). | The Steam release's margins (opt-in, from the player's own copy) and its camera are in (2026-10-24; [WIDESCREEN.md](WIDESCREEN.md)). **Open:** the art where the margins stop short of the port's sides (the owner's to draw: at 16:9 the port's side is 71 px, the Steam release's 24), animated tiles in the margins (baked once per location), and the builder's cases that hang on runtime flags (0x50/0x51, 0x16F, 0x174, 0x176-0x178, 0x1BC/0x1BD's tables and 0x1DB's clear, set by event code; 0xAD's priority pass) and 0x1B0's own path. The fixed per-location cases (tables, BG2 as a background, 0x16C's shift, BG3's plane and fill) are in (2026-12-15, `room_cases` in `tools/steam_wide.py`). | `fieldWideMask`, `fieldWideExtPic` in `src/app/field_wide.c`; `src/mods/widext.c`; `CtFieldSceneBakeExt` in `src/render/scene.c`; `tools/steam_wide.py` | M |
| X5 | **Battle effect layers in widescreen** (#47). | The arena, the colour-math flashes and the HUD band reach the sides; of the 56 single techs, the Flare's fire was the one layer that stopped at the view, fixed 2026-12-12 (`wide-battle-fx-flare-reaches-the-sides`); a shake's stripe at the view's edge in the attract, fixed 2026-12-12 (`wide-attract-087-zombor-side-hold-and-shake-margin`). The dual and triple techs surveyed 2026-12-13 (`tools/wide_fx_cmp.py combo`, every second frame of each, all 60 seen firing): no seam but **73** (Marle/Lucca/Ayla), whose flashes gave the sides the next frame's fixed colour (the wide compose started from the carry the view's compose left), fixed 2026-12-13 (`wide-battle-fx-combo-73-sides-take-the-frames-fixed-colour`). The enemies' attacks and techs surveyed 2026-12-13 (`tools/wide_fx_cmp.py enemy`, every id 00-FF in the forest's fight: 714 actions, 108 distinct): no frame with an excess of 40, worst 30; enemy 25's B4 leans on the Flare's BG3 mirror (`wide-battle-fx-enemy-25-tech-b4-reaches-the-sides`). The row shakes surveyed 2026-12-13: 30 of the 210 enemies that act arm the screen shake (`CT_BATTLE_SHAKETRACE`, up to 629 frames), every frame graded in the survey above; the sides shake with the view (`wide-battle-fx-enemy-5c-shake-moves-the-sides`: sides without the shake take 5C's worst excess 10 -> 34). X5's survey is complete. | `CtBattleFxLayerComposeWide`, `tools/wide_fx_cmp.py`, `tools/widescreen_check.py forest` | M |
| X6 | **The overworld's frames between flatten sprite layers** (#48): a sprite moving off another uncovers the map, not the sprite under it. The field already keeps every sprite's pixels. | Fix if reported. | `src/mods/motion.c` | S |
| X7 | **Zero-latency frames between** (#49): extrapolation instead of interpolation. | Skipped on purpose: extrapolation overshoots. Only if the owner asks. | `src/mods/motion.c` | M |
| X12 | **Objects that pop in the sides** (#50): scripts that show, hide or place an object just past the 256 columns, where the SNES never let it be seen (070's bird). `CT_WIDEPOP=1` lists them ([DEBUG_SURFACE.md](DEBUG_SURFACE.md)). | Done 2026-12-22, scene by scene as the Steam release does (the owner's decision): 015, 02F, 070, 087, 091 ([notes](../disasm/notes/wide_side_scenes.md)). Another scene found is a row more in the table. | `src/app/field_wide_scenes.c` | M |
| X13 | **The picture at any resolution** (#51): a picture whose size in SNES pixels follows the display, at an exact integer scale with no border. | R0 done (2026-11-06), R1's first step done (2026-12-12), R2-R5 done (2026-12-13; the fights' HUD with R6); R6 done 2026-12-14 (the world map, the fights with their spell effects, the special sequences, the title, the gate warp); R1 closed with it. The menus' layout is X3's. The plan: [below](#the-picture-at-any-resolution-x13). | `hostDstRect`, `hostWideW` in `src/app/field.c`; `CAMH` in `src/render/field_canvas.h`; [WIDESCREEN.md](WIDESCREEN.md) | XL |
| X15 | **Packs of every kind** (1.1): a folder replaces music, sound effects, texts and the art of the techs, without programming. | The rule for each: the game runs on its own data, the pack changes only what is heard or drawn. **In:** songs as WAV, and the sound effects, with the game's 379 exported to start from (2027-01-01). **Left, in this order:** (1) the game's songs exported, and a list of where each song and effect is used; (2) dialogue, drawn in place of the original whose length goes on setting the box's time, page by page as the window shows them, with extra letters for accents; (3) the names of items, techs and enemies and the items' descriptions, at the places that draw them and never in `mMapName`, which a typed box reads too; (4) the sprites of the techs; (5) a pack brought to Android from a .zip; (6) OGG songs. | `src/mods/soundpack.c`, `src/mods/artpack.c`, [ART_PACKS.md](ART_PACKS.md) | L |
| X14 | **Follow the screen's refresh** (#69): judder at 60 Hz when the screen is a little off 60 Hz. | The mod is in (2026-12-12, opt-in): with VSync on a screen within 1.25% of 60 Hz, one game frame per refresh, the sound resampled. Measured on a model of a VSync'd screen. **Open:** a real display and sound device; whether it is the reporter's judder (a `CT_PACE_LOG` from their machine tells); screens of 120 Hz and up. | `hostDisplaySync` in `src/app/field.c`, [host_display_sync.md](../disasm/notes/host_display_sync.md), `tools/pace_judder.py` | S |

Closed:

- X2, the race's curtain crosses the whole wide picture (2026-12-12, #44; `wide-race-curtain-crosses-the-whole-picture`).
- X4b, still backdrops mirrored about the 256 view (2026-10-22; `CtFieldSceneSetStill` in `src/render/scene.c`, `fieldWideStillBits` in `src/app/field_wide.c`).
- X8, tooltips on every mod (2026-10-11): keep it so for each new mod (`src/platform/overlay.cpp`).
- X9, the mod "Fill the bottom lines" (2026-10-23, refined 2026-10-25/26; `fillBoxBegin` / `fillBoxEnd` in `src/render/host_text.c`).
- X10, copies past a room's edge: the option "Narrow rooms" removed, only a background goes on past an edge (2026-10-23; `fieldBeyondLayers` in `src/app/field_wide.c`).
- X11, the owner's widescreen round of 2026-10-23, six reports (2026-10-24; [WIDESCREEN.md](WIDESCREEN.md)). Not reproduced: the scene before Zombor repeating a side.

### The picture at any resolution (X13)

**The goal.** Today the picture is W x 224: W = 256, or the widescreen's columns for a fixed aspect (16:9, 16:10,
21:9), and the scale modes fit it to the screen. The plan makes the height a variable too: the picture is W x H,
H >= 224, picked from the display so that an integer factor k fills it exactly:

    k = floor(screen height / 224),  H = screen height / k,  W = screen width / k

| Display | k | Picture (SNES pixels) |
|---|---|---|
| 1920 x 1080 | 4 | 480 x 270 |
| 2560 x 1440, 3840 x 2160 | 6, 9 | 426 x 240 |
| 1280 x 800 (Steam Deck) | 3 | 426 x 266 |
| 1280 x 720 | 3 | 426 x 240 |

(a remainder under one pixel stays black). The 256 x 224 the ROM draws stays the middle of the picture and keeps every
rule of the mandate: everything past it is a mod's, drawn by the same rules the widescreen's sides follow
([WIDESCREEN.md](WIDESCREEN.md)). Off (the default, and every headless run) the game is the cartridge's.

**The phases.** Each lands on its own, behind its option, and leaves the vanilla game byte-identical:

- **R0, the overscan scale -- done 2026-11-06** (issue #9): `scale=overscan`, k = ceil(height / 224), the lines that do
  not fit cut where the game draws nothing.
- **R1, the picture's height as a variable** (#52) -- **first step done 2026-12-12**: `widescreen=display` sizes the
  picture from the output and shows it at k with no border (`display-picture-size-follows-the-screen`); the W x H lives
  in the host (`hostDisplayPic`, `hostPicH`, `hostDstRect`). **Closed 2026-12-14 with R6:** each composer draws its lines past the
  224 into a band of its own (`g_tallPic`, shown by `hostPadH`), so the composition buffers stayed 224
  lines tall (`CAMH` in `src/render/field_canvas.h`, the 224s of `battle.c`, `seq_pic.c`, `world.c`, the title); `CT_SHOTS`
  still writes the composed 256 x 224.
- **R2, the field's extra lines** (#53) -- **done 2026-12-13**: `fieldTallRows` / `fieldTallViewY` in `src/app/field_tall.c`
  ([WIDESCREEN.md](WIDESCREEN.md#the-displays-picture), check `display-extra-lines-show-the-room`); the bands past a room's
  top and bottom take the sides' rule, black as the option `extra_lines_past_edge` (the recommended answer to the open decision (1) below). The view's vertical place in the taller picture, as `fieldWideViewX` places it
  horizontally: the 224 centred on the ROM's camera and clamped to the room; the map's rows above and below drawn from the
  map; past a room's top or bottom what the sides show past an edge. A room exactly one screen tall then shows black
  bands inside the picture: what fills them is open (below).
- **R3, objects in the extra lines** (#54) -- **done 2026-12-13**: `fieldTallSprites` in `src/app/field_tall.c` (the check
  `display-extra-lines-show-the-room`, its `objects` count). The ROM only latches and animates an object inside its own
  window (C0/A88D's view and band); one it draws shows the view's frame, one seen only in the extra lines is drawn
  picture-only with its own playback (`tallPlay`, as the sides' `sidePlay`). Objects that pop in or out just past the view (X12) do so
  vertically.
- **R4, the per-line effects** (#55) -- done 2026-12-13 (WIDESCREEN.md, "The field's extra lines"; the check's `effects` count). The tables the SNES applies line by line hold 224 entries: the windows and the iris
  (channel 5), the wipes, the wave on channel 3, the colour gradients, the fights' per-line records. Each needs a rule for
  the lines past 224 -- the nearest line's entry, as the sides take the nearest column's -- checked per effect, like X5.
- **R5, the boxes and the HUD** (#56) -- the field's boxes done 2026-12-13 (WIDESCREEN.md, "The field's extra lines"); the fights' HUD strip and message window go with R6, which brings the fights into the taller picture. The dialogue window, the fights' HUD strip and message window placed in proportion
  of the taller picture: "Fill the bottom lines"' rule (`fillBoxDyOf`) with the extra height.
- **R6, the other composers** (#57) -- **done 2026-12-14**: the world map done 2026-12-14 (its rows past the view, its era placard at the picture's bottom; WIDESCREEN.md); the fights done 2026-12-14 (the arena past the view, the HUD strip and message window in proportion; no fighter past the view, as in the sides -- the battle's sprites are the 256 view's; the spell effects going on there); the special sequences done 2026-12-14 (a native stage's layers past the top and bottom); the title done 2026-12-14 (mode 7's plane past the top and bottom); the gate warp done 2026-12-14 (its sides too, the tunnel's texture going on). The world map (its rows past the view, its era label), the fights (arena layers are
  32 tile rows: past 256 lines they wrap), the special sequences and the title, each with its own height. The screens
  drawn for 256 x 224 (menus, shops, naming, loading) stay centred with a border until X3 gives them a layout.

**Open decisions (the owner's).** (1) What fills the extra lines past a room's top and bottom: asked 2026-12-13; until the
owner answers, R2 takes the recommended option -- what the sides show past an edge (a background going on, else black) --
with black as a setting (`extra_lines_past_edge`). (2) Whether
"the display's" picture replaces the fixed aspect list or joins it. (3) The menus' layout (X3).

---

## 5. Tooling and documentation

No tooling item is open. One standing rule:

- **T7, notes written in English.** The dossiers are English; the agents' working memory is not part of the repository.
  Decisions and open items that matter belong in `disasm/notes/`, this roadmap, or [DECISIONS.md](DECISIONS.md).

Closed:

- T1, continuous integration: `.github/workflows/ci.yml` builds on Linux and Windows (macOS by hand) and runs the ROM-free suite
  ([TESTING.md](TESTING.md#the-github-ci-githubworkflowsciyml)). Left: the Android build runs only in the release
  workflow (`release.yml`), and `tools/release/scan_rom_leaks.py` needs the ROM, so it stays a local step.
- T2, Linux parity (2026-12-11, #58; [INFRA.md](INFRA.md#build)). Left: the option pictures' OpenMP speed not measured in
  the game on Linux; clang builds (macOS) draw them on one core.
- T3, the suite's attract vehicle plays the power-on (2026-10-21; [DECISIONS.md](DECISIONS.md#2026-10-21-the-attract-vehicle-plays-the-power-on)).
- T4, the battle census's disk use (2026-10-08; `BATTLE_AB_KEEP=1` keeps the frames).
- T5, `docs/TESTING.md` current, SKIPs listed with the command that makes each input (2026-12-11, #59).
- T6, root clutter: no tool reads or writes a fixed name at the root (2026-12-12, #60).
- T8, `options-widescreen-view-equals-the-256-picture` re-pinned (2026-10-11).

---

## 6. What is not portable (the floor)

Stated so that completion can be declared rather than chased:

- **Field ops `DF`/`E1`** reset the stack pointer and never return to the runner. The engine runs them as the
  `C0/0000` reboot they are, but `--sweepops` cannot grade them. **Op `A3`** is the ROM's panic stub. Together these
  are 88 of the VM's static sites.
- **DMA is invisible to the write census** (`snes/dma.c` writes the bus directly), so a census reports DMA as a
  class.
- **`ct_lz_decompress` is a rewrite**, graded on its output (the whole decompressed heap and the size report), not
  on the ROM's scratch bytes.
- **Timing-only residuals from hardware speed** (F1, F17) are documented rather than reproduced, per the
  2026-10-09 decision.
