# The playthrough's DIFFERENT legs, one by one (2026-11-08)

Every leg `playthrough-legs-vs-rule-cartridge` pins as DIFFERENT, taken in route order from the CARTRIDGE's state (no
harness pokes, no state carried between legs): `tools/playthrough_triage.py` grades the end state (story / items / stats /
party / gold / loc / tile); a GAMEPLAY-DIFFERENT leg is then aligned (`build/_pt77/align3.py`: the keys moved onto the
game's own events, as a player reacting would -- the port's memory is never touched). A leg is closed only as
**timing** (aligned SYNC-ONLY, end regions the same, the warps named and their class one the rules accept) or **fixed**
(the port's mechanism corrected from the ROM + oracle, the suite green). Nothing moves on while a leg is open.

Build: main 28ccdba (the battle host fresh per fight) + the two fixes below (the run-away counter's CF pass, leg 85; frame B's
C1/3714 after the menu pass, leg 91). With both, the pinned cmp: 91, 92 and 94 SAME (76/137); 71 and 86 turn DIFFERENT on the
end picture only (every gameplay chain equal; 71 aligned SYNC-ONLY, its run-away counter now starts f3177 on both sides).

| leg | triage | aligned | verdict |
|---|---|---|---|
| 07 merchant | GAMEPLAY-SAME | -- | timing (picture only; fix07 load clock, closed 2026-10-13) |
| 20 forest fights | GAMEPLAY-SAME | -- | timing (picture only) |
| 24 sanctum hall | DIFFERENT (gold, a Tonic, stats, $7F:01EE, loc) | SYNC-ONLY, 2 warps [f3008-3 f9334-1], end regions same | **timing**: f3008 = fight 1's exit 3 frames early (the battle-exit SPC fade lattice, battle_exit_fade_poll.md; CLAUDE.md 2026-11-07); fight 1 itself identical (every window and `$26` draw on the same frame) |
| 25 sanctum switches | DIFFERENT (story, items, stats, gold, loc) | SYNC-ONLY, 4 warps [f8397+1 f18818+1 f30731-1 f34550-1], end regions same | **timing**: all four warps sit on a fight's exit (`$95D5` -> 80 on that very frame): the battle-exit class |
| 33 escape | GAMEPLAY-SAME | -- | timing |
| 43 arris info center | DIFFERENT (story, stats, gold, loc) | SYNC-ONLY, 5 warps [f2257+1 f3793+1 f5751-1 f6666-1 f8384-1], end regions same | **timing**: f2257/f5751/f8384 on fight exits (`$95D5` -> 80); f3793/f6666 on a fight's first window (`$95D5` -> 00): the boot waits on the battle set's upload, whose pace in C7 is the same SPC lattice (battle_exit_fade_poll.md sec. 3) |
| 45 bike key | DIFFERENT (port: game over at f25745 -> title) | SYNC-ONLY, 1 warp [f4231+1], end regions same | **timing**: f4231 = the fade-in after 0D7's load (`$0119` 00 -> 01): the NMI-off load length class. With the keys 1 frame off from there, seat 0's queued window (cart f6584) met other presses and the party starved |
| 48 lab32 road | GAMEPLAY-SAME | -- | timing |
| 51 security | DIFFERENT (stats: Crono's HP, 2 bytes) | -- | **timing** (user decision 2026-11-07): fight 1's exit 2 frames early -> play clock -> C0/0C70's `$01F8` seed at 0E5 (17 vs 19) -> robot 0B's path (f4956) -> another fight. Measured chain in battle_exit_fade_poll.md |
| 54 r-series | DIFFERENT (port: game over at f15692) | SYNC-ONLY, 3 warps [f349+1 f27828+1 f31177+2], end regions same | **timing**: all three on a load's fade-in (`$0119` 00 -> 01): the NMI-off load length class. The R-Series fight's win needs its presses on the frame -- one frame from f349 on lost it. Graded again 2026-12-25: "The verdicts on legs that begin with a button held" |
| 56 medina gate | GAMEPLAY-SAME | -- | timing |
| 62 steel saber | (pinned SAME; DIFFERENT on the end picture, 54011 px, since the run-off's pre-roll is the cartridge's 21 -- 2026-11-10; every gameplay chain equal) | SYNC-ONLY, 12 warps [f213+1 f6428+2 f6927+2 f7729+1 f10032+1 f15069+1 f15890+1 f16426-1 f19248-1 f22850-1 f23192+1 f23368-1], end regions same | **timing**: the leg's four run-offs (opened f2254, f6159, f18909, f22547) keep the cartridge's offsets on both sides (`$CA32` +9, `$5D9B` +21, their falls +199 / +200, `$A013` 0 at +206); what moves is around them -- three world loads (1F1 f213, 1F0 f10032, 1F1 f23192), six load fade-ins (f6927, f7729, f15069, f15890, f16426, f23368), a fight exit (f6428) and the two fled fights' hand-backs (f19248, f22850). With the cartridge's pad unwarped the fourth fight begins a frame apart and its L+R hold loses a race to an action (`$9877` = 16 at f22451; the run-off opens 164 frames after the cartridge's), so the leg ends 161 frames behind on another picture. The old SAME had the run-off's extra frame cancelling an exit's missing one |
| 63 zombor | DIFFERENT (port: game over) | SYNC-ONLY, 1 warp [f587+2], end regions same | **timing**: f587 = a load's fade-in (load length class) |
| 64 to denadoro | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11, found from 134): the end picture's 463 px were sprites under BG priority-1 pixels that have the colour math -- the sprite is that pixel's sub pixel and shows through (disasm/notes/field_bg3_wave_and_obj_under_bg.md sec. 3). It had been filed as timing unseen; the pinned cmp is SAME (0 px) |
| 65 denadoro | SAME until 2026-11-13; DIFFERENT (ctrl: a three-frame blip at the leg's end) since the effect teardown's menu pass is made after its frame's NMI | SYNC-ONLY, 6 warps [f36160+1 f39818-1 f54854+2 f60670-2 f80673+1 f81489+1], end regions same | **timing** (the battle-exit SPC fade lattice, battle_exit_fade_poll.md): the pass's cursor blips leave a frame earlier -- on the cartridge's own frames now (f33322 / f33334, f37959 / f37971, f43178 / f43190; a frame late before) -- and the exits' poll of `$2141` then releases on another step (01 01 00 where it read 02 02 01 01 00): control back f68297 / f69712 / f80719 / f80873 / f80968 for the cartridge's f68301 / f69711 / f80718 / f80872 / f80966 (before: f68299 / f69711 / f80718 / f80872 / f80966). After the last one the control drops for three frames (f80969-f80971), which the cartridge's does not -- the leg's DIFFERENT. The in-fight rows and the battle's trace are identical with and without the change up to each module's exit (battle_picture_lags.md sec. 4) |
| 67 masa & mune | SAME | -- | **picture FIXED** (2026-11-11), two port bugs: (1) with 68, the 600 A.D. map's mist (7919 px -> 126); (2) the 126 left were the second follower's walk frame, a frame apart from the lead's -- the leg ends inside the map's armed event (scene 097's cell) and the port started it a pass late: the lead's init C2/34F8 is its block's first visit, in the pass whose bootstrap allocates it, and the scanner starts the event in that pass; the port's host initialised the lead a frame later (disasm/notes/ow_event_cells.md sec. 5). The pinned cmp is SAME (0 px); `playthrough-leg-67-map-event-in-the-spawn-pass-vs-cartridge` and `leg-window-map-entry-event-spawn-pass-vs-cartridge` pin it |
| 68 porre | GAMEPLAY-SAME | -- | **picture FIXED** with 131 (2026-11-11; 7749 px, the 600 A.D. map's mist, filed as timing unseen): the map's dust / mist is BG3 under a per-line H table that HDMA reads from RAM while the picture is drawn: its words are the running pass's (the rest of the camera is the NMI's latch) and a word is the NEXT line's; the port drew the latched table a word late (disasm/notes/ow_bg3_animator.md, its last section). The pinned cmp is SAME (0 px); `playthrough-leg-68-map-mist-line-table-vs-cartridge` pins it |
| 70 bent hilt | DIFFERENT (items: `$2413` 00/51) | SYNC-ONLY, 3 warps [f147+1 f1826+1 f3178+2] (a fade-in, a fight exit, a fade-in), end regions items `$2413` 00/51 | **timing (the leg's cut)**: obj 10 (08D) runs `5A 69 / CA 51` on a 3-frame cadence; the cartridge's visit that adds item 51 is f5618, the frame after the leg's last, and the cartridge holds `$2413` = 51 x1 at 71's end; the port's dump at its warped end (+4) is one visit later. Same op, same slot |
| 72 mystic mountain | GAMEPLAY-SAME | -- | **picture FIXED, the rest timing** (2026-11-11): the End of Time's wave (disasm/notes/field_bg3_wave_and_obj_under_bg.md) takes the end picture from 3396 px to 63. The 63 are a wedge of the platform's glow at rows 200-210, a palette animation a frame off the lag the rest fits at; from the leg's own end state, both sides idle, the picture is the cartridge's (0 px at +40): the drawing is right, the leg ends on another frame of the cycle |
| 73 ayla | DIFFERENT (story, items, stats) | SYNC-ONLY, 4 warps [f640+1 f933+1 f7744+2 f16105-1], end regions same | **timing**: f640/f933 fade-ins (load length), f7744/f16105 fight exits |
| 76 forest maze | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11, found from 134): the end picture's 150 px were sprites under BG priority-1 pixels that have the colour math -- the sprite is that pixel's sub pixel and shows through (disasm/notes/field_bg3_wave_and_obj_under_bg.md sec. 3). It had been filed as timing unseen; the pinned cmp is SAME (0 px) |
| 83 gate home | GAMEPLAY-SAME | -- | **picture FIXED, the rest timing** (2026-11-11): the wave takes the end picture from 3588 px to 258. The 258 are the caps of the five pillars of light (an animated tile, one step of its cycle apart) and the rim of the lead standing in one; from the leg's own end state, both sides idle, 0 px at +40 |
| 84 masamune reforged | GAMEPLAY-SAME | -- | timing |
| 71 melchior | (pinned SAME; with the flee fixes DIFFERENT on the end picture only; SAME again, picture 0 px, since the run-off's pre-roll is 21 -- 2026-11-10) | with the flee fix: SYNC-ONLY, 8 warps, end regions same | **timing**, then **fixed**: the flee fix's check -- fight 2's run-away counter starts f3177 on both sides; the end picture's 53982 px were the run-off action one frame late (battle_flee.md sec. 8, leg 107's row) |
| 86 magic cave | (pinned SAME; with the fixes DIFFERENT on the end picture only, 117 px at -2) | -- | timing (picture only; every gameplay chain equal); the leg ends inside a walk -- at its end state the lead's `$1900` is 0010 and with an idle pad the cartridge takes one more pixel (`$1800` 06A0 -> 06B0), so the 117 px are the lead a step apart, not its drawing) |
| 85 frog joins | DIFFERENT (story, stats, party, loc) | main: DIVERGES (f13329 ctrl -9). **With the flee fix**: SYNC-ONLY, 18 warps, end regions same | **FIXED (port bug)**: the fled fight's escape came 6 frames early -- the port counted the run-away counter (CF/E706) before the bank-CF frame-service pass starts (the band's arm, as CF/E5AD / CF/E73E): `$99CF` ran ahead, the command window closed at f5077 against f5083, the exit 7 early, the clock 7 behind, `$01F8` 22 against 28 at 08C, NPC 12's wander another path. battle.c `cfPass` gate. Remaining warps: fight exits +-2, the NPC meet (f13329, rolls -> decision 2) |
| 87 magus lair | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11; 299 px at every lag from the leg's end state): loc 0A5's dead trees are BG3 priority-1 tiles and its bats OBJ of priority 3; under BGMODE 09 (the field NMI's C0/EA7D) BG3.1 is above every OBJ, so the bats hang behind the silhouettes -- the port drew every sprite over BG3's priority tiles (disasm/notes/field_bg3_wave_and_obj_under_bg.md sec. 7). It had been filed as timing unseen; the pinned cmp is SAME (0 px), `field-picture-bg3-above-every-sprite-vs-cartridge` pins it |
| 91 flea | DIFFERENT (gold, hp, picture) | flee build: SYNC-ONLY, 11 warps [f285+1, then ten inside Flea's fight, -1..+3, each on an action's end], end regions same | **FIXED (port bug)**: the idle loop's frame B runs C1/3714 AFTER its menu pass (C1/10C4 INC $E5, C1/10C6-10DA, C1/10DC JSR C1/3714); the port ran it before. At the command confirm (cart f30969: `$99E0` 40 -> 00, `$B18B` 03 -> 02) the cartridge's mode machine stepped Flea's cadence `$9897` (02 -> 01), the port's still saw the Wait submenu; after the action her walk segment (`$98A7`) armed a frame late, ended a step short ((165,150) against (167,152)), and every later Flea action slid from 2 px off: SLIDE n=28 against 27, the action 2 frames longer, the ATB behind it. battle.c `mvDefer` (frame B's C1/3714 after the menu pass). Verified: `$9897`, the walk and her f35175 foot (136,121) equal |
| 92 slash | DIFFERENT (gold, hp, picture) | flee build: SYNC-ONLY, 8 warps [f1295+1 f4680-1 f30849+1 f32185-1 f102884+1 f108153-1 f108519-1 f109560+1], end regions same | **timing**: f1295/f30849/f32185/f108153/f108519 load fade-ins (`$0119` 00 -> 01); f4680/f102884 fight exits (`$95D5` -> 80); f109560 Slash's fight's first window (`$95D5` FF from f109472 -> 00: the boot's upload pace) |
| 88 porre shopping | GAMEPLAY-SAME | -- | fixed with 87 (the same room, 299 px): the pinned cmp SAME (0 px) |
| 93 ozzie way | DIFFERENT (picture; pinned) | with the three fixes: SYNC-ONLY, 6 warps [f51737+1 f60844+1 f91416-1 f93707-1 f97134-2 f100223-1] -- every one a fight's exit (`$95D5` -> 80), end regions same | **FIXED x3, then timing**: (1) 0A7 f25869, an op 0xDA reset the follower ring after follower obj 2's own B0 had advanced on the old cursors (ct_vm_party.c g_daObj, 52402e0); (2) the equip menu's list slide left `$22-$27` in the direct page and `$27` is the battle's iteration counter, so Crono's first box came a menu pass early (field.c menuEqSlideDp, a696d14); (3) a removed battle enemy keeps its step in flight -- C0/07F3 clears no mover -- obj 19 on 1BE stepped at f87861 (CtSceneBattleRemoveObj, 2c60584). What is left is the battle-exit fade lattice |
| 94 ozzie barrier | GAMEPLAY-SAME | -- | timing |
| 95 magus | DIFFERENT (port: end dump missed) | with the fix: SYNC-ONLY, 3 warps [f1270+1 f83984-2 f85154-1], end regions same | **FIXED (port bug)**: 1BF's opening walk -- the lead's B0 pushes the ring before a ten-frame song wait and the step comes after it; the port gated the push on the lead having moved and cleared `$1D32` during the wait, so the ring lost an entry and both followers ran a frame behind (the opening's -4/-2/+2 warps). The push's gate decoded (C0/9E29) and `$1D32` kept while parked (party_follower_ring.md, 2026-11-08). Left, timing: f83984-2 is the field menu's opening (its stash, an NMI-off stretch: `$95D5`/`$A013` are the menu's scratch there, written with `$0D9A`/`$0D13` the frame it opens, 18 frames after the key on the cartridge, 16 on the port), f1270 a fight's start and f85154 a fade-in -- the load-length class **End picture, read 2026-11-11: timing (a roll the clock moved).** The 11 px (at port -2) are the lead's eyes: on the cartridge his idle blink runs at the cut (`$1682` = 21, the roll C0/A232 at f91773), in the port it does not (`$1682` = 00, its roll at f91770). Both rolled on the idle counter's boundary; the cursor `$01F8` they read is 3 apart -- 14 / 11 from loc 10F's load (f85146 / f85144) and 11 / 0E from loc 113's (f88608 / f88606), the play clock C0/0C70 seeds it from, moved by this leg's warps -- so `$FE00[$13]` armed the blink and `$FE00[$10]` did not. From the cartridge's own end state both sides draw the same blink (the one-state sweep: 0 px). |
| 96 laruba | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11, found from 134): the end picture's 813 px were sprites under BG priority-1 pixels that have the colour math -- the sprite is that pixel's sub pixel and shows through (disasm/notes/field_bg3_wave_and_obj_under_bg.md sec. 3). It had been filed as timing unseen; the pinned cmp is SAME (0 px) |
| 101 ioka rest | GAMEPLAY-SAME | -- | **picture FIXED** with 125 (2026-11-11; 5 px at -2): the party's order on one pixel, the party tail's exit. It had been filed as timing unseen; the pinned cmp is SAME (0 px) |
| 106 end of time | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11, found from 134; 3325 px): the End of Time's sky is BG3 under the window wave (`$1DF9`), which the port did not draw, and the lead in a pillar of light is the pillar's sub pixel (disasm/notes/field_bg3_wave_and_obj_under_bg.md). It had been filed as timing unseen; the pinned cmp is SAME (0 px), and `field-picture-end-of-time-pillar-vs-cartridge` pins the picture from this leg's end state |
| 113 algetty shop | (pinned SAME; DIFFERENT on the end picture since bc6478c) | ring fix build: the five fights' acks early by 12/10/7/4/16 (f8021/14584/21553/23546/38007 against f8009/14574/21546/23542/37991); every victory (`$A0FE`) within 3 and fight 1's three result lines on the cartridge's frames (f7564/7758/7952) | **timing (user decision 2026-11-07, the battle exit follows the SPC fade)**: the whole gap is the exit's fade wait -- the cartridge posts the fade at f7975 and CD/0432 polls the driver's fade count for 36 frames before C0/1BE6's `11 45 B0` (f8011); the port's exit leaves 16 frames after its post (battle f7450 -> 7466). The fade's tick lattice is the decided class; the size here (up to 16, always early) is noted for a look at the driver's fade under this song. Before bc6478c the same acks were early too: the old pin's SAME was the end picture coinciding (its ring was an entry behind for 1706 frames) |
| 115 dalton | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11, found from 134): the end picture's 444 px were sprites under BG priority-1 pixels that have the colour math -- the sprite is that pixel's sub pixel and shows through (disasm/notes/field_bg3_wave_and_obj_under_bg.md sec. 3). It had been filed as timing unseen; the pinned cmp is SAME (0 px) |

| 97 dactyl nest | DIFFERENT (port: end dump missed) | with the fix: **SYNC-ONLY after 0 warps**, end regions same; the pinned cmp SAME | **FIXED (port bug)**: the battle pose machine C1/424C publishes a combatant's window from the tables the staging laid (C1/4283-42C9: `$96DB/$A214`, `$966E`, `$A2C8`, `$A1FE,Y`) and never reads the alive list `$AF02`; the port took the enemy id from `$AF02` and stopped the window on FF. Slot 6 (id 61) attacks at f2382 off the list (`$AF02+6` = FF since f2359): the cartridge publishes its anim 03 at f2386, which takes the publish slot the victim's `06 03` then waits a frame for; the port's victim went a frame early, and every later window with it. battle.c battleAscPoseTick reads the staged id (`$AF0D`) |

| 99 kino | DIFFERENT (picture) | SYNC-ONLY, 4 warps [f3958+1 f6460+1 f10880-1 f14979+1], end regions same | **timing**: three fight exits (`$95D5` -> 80) and a fade-in |

| 102 nizbel | DIFFERENT (hp, picture) | with the fixes: **SAME**; SYNC-ONLY, 3 warps [f357+1 f15210-1 f19212+1] (a load, two fight exits), end regions same | **FIXED (two port bugs)**: (1) op D9's ring reset (C0/327D) is op DA's and a follower below its object advances first (dc3da14; party_follower_ring.md 2026-11-09) -- two enemy actions had run 2 and 1 frames long on PCs staged 1 px low; (2) a decoded counter runs C1/4058 on its decode frame (1aec7ef; battle_counter_gating.md 8.7): CC/F0E6's `$9931` restart sets the counter's menu-pass phase, which the port put two frames early, so a held Left switched the chooser at f6410 for f6412 |

| 103 lever rest | DIFFERENT | SYNC-ONLY, 6 warps [f1719+1 f7513+1 f11031-1 f12537+1 f13659-1 f14784+1], end regions same | **timing**: four load fade-ins (`$0119` 00 -> 01), a fight exit (`$95D5` -> 80), a load (1F3) |

| 104 black tyrano | DIFFERENT (port: end dump missed) | SYNC-ONLY, 4 warps [f12816-1 f17200-2 f19023+1 f42448+1], end regions same | **timing**: two fight exits (`$95D5` -> 80), two load fade-ins (`$0119` 00 -> 01) |

| 105 zeal | DIFFERENT (loc) | with the fixes: **SAME**; SYNC-ONLY, 13 warps [f1728+1 f6098+1 f6643+1 f8421+1 f8778+1 f11047+1 f11980+1 f13651+1 f16802+1 f22043+2 f27597-1 f49416+1 f51290+1] (load fade-ins and world loads), end regions same | **FIXED (two port bugs)**: (1) loc 185's map has an RLE plane that reads on past its packet through `$2180` (C0/A521): the walk refused it and a median priced 26 black frames for 34 (4492a63, field_load_cost.md sec. 18); (2) the world entrance is taken on the lead's input frame with A HELD (C2/3577 -> 35E5), the port took A's first frame only, which fell inside the step onto the skyway (eb4c209, menu2_overworld_entry.md 2.3.1) |

| 100 lair grind | DIFFERENT (picture, stats) | with the fixes: SYNC-ONLY, 35 warps (16 load fade-ins, 16 fight exits `$95D5` -> 80, 3 fights' first windows `$95D5` 80 -> 00), end regions same | **FIXED (four port bugs)**: (1) C1/881C ends with C1/AC46: the target lists back to FF after every pass (dba6ad9) -- a tech's victims stayed behind a physical attack's target and armed a false counter, whose walk shortened an action by 4 frames; (2) op D9's ring reset is op DA's and a follower below its object advances first (dc3da14) -- Marle and Lucca staged 1 px low, an effect a frame long; (3) a decoded counter's C1/4058 on its decode frame (1aec7ef); (4) Ayla's weapon is 0x44 + level / 24 at every boot (C1/FABE, 00db969) -- the end stats' `$27B9` 45/44 and `$27D5` 19/14 |

| 107 keepers dome | DIFFERENT | with the fix: SYNC-ONLY, 16 warps [f3900+1 f4191+1 f5326+1 f7337-1 f7847+1 f10321+2 f12008+2 f12696+2 f13304+1 f13547-1 f14903-1 f18372-1 f24734-1 f39832+2 f60672+1 f64637-1], end regions same | **FIXED (port bug), then timing**: the run-off action (`$9877` = 79, opened f11727) ran one frame long -- the port's pre-roll was the observed constant 22, and the effect load of an id with no sheets (86; 7B..7F by the listing) has no wait: CD/0EF8 `JSR CD/0E9D / BCC ->0F42` copies four ids and returns, CD/0D33 arms, so the arm is open+9 and the script's first op open+21 (`$CA32` f11736, `$5D9B` f11748, `$A013` 0 at f11933; the forest fixture gives the same +9 / +21 / +206). battle.c CT_FLEE_ACT_PREROLL 21 and battleActPreroll's no-sheet class (battle_flee.md sec. 8); the three forest flee checks re-pinned, leg 71's end picture 0 px with it. Warps: six load fade-ins (f3900, f4191, f12696, f13547, f24734, f64637), three world loads (1F2: f7847, f13304, f60672), six fight exits (`$95D5` -> 80: f7337, f10321, f12008 -- the fled fight's --, f14903, f18372, f39832), a fight's first window (f5326) |

| 109 mt woe climb | DIFFERENT (ctrl) | `--tol 40`: SYNC-ONLY, 3 warps [f22618-1 f87164-16 f107381-17], end tile (24,5)/(25,5) | **timing**: f87164 / f107381 are fight exits whose victory (`$A0FE`) lands on the cartridge's frame (f86071) while the cartridge's exit waits on the SPC fade 36 frames (post f87115, C0/1BE6 `11 29` f87151) and the port's leaves 16-17 earlier -- the 2026-11-07 class, as leg 113's; f22618 a fade-in. The end tile: every position change of objects 0-7 and `$0197` from f107381 to the leg's last frame lands on the same frame on both sides (chgcmp, no difference): the port's end dump is sampled a frame apart while the lead crosses a tile edge |
| 114 giga gaia | DIFFERENT | SYNC-ONLY, 23 warps, end regions same: six fight exits f6917/13870/23211/26229/31451/34700 -13..-18 (the class of 109 / 113, the SPC fade lattice; by the pattern, their victories not measured one by one), load fade-ins and world loads (+-1), and f39658-1: the fight's whole action list runs one frame early from its first `$A013` on (f38634 / f38633), no drift inside it, so the boot's pace (first window class) | **fixed + timing**: effect program ops 80 0C / 0D and C2, `$A012`'s two steps (3d5f5d2), op 12 on track 4 (2e2234a) |
| 116 ocean palace halls | DIFFERENT | with the fixes, and the cartridge's clock and cursor put back at the first load (`$0400` = `$01F8` = 1D at f2095: the 2026-11-07 class): SYNC-ONLY, 15 warps [f2144-4 f2737-1 f17687-1 f19508-1 f27407+1 f52421-1 f65411-1 f74919+1 f76414-1 f76782-1 f87446+1 f99777-1 f108858+1 f124778+1 f132672+1], end regions same | **FIXED (two port bugs), then timing**: (1) the battle's main loop counts its iterations in `$0027` (C1/8121) and never initialises it; the parity it starts on picks which iterations run the cursor pass and the handlers. On the cartridge the byte is what the last MENU left on the direct page (the field never writes `$0000-$00FF`); the port kept its own direct page across a menu, so the fight at f87971 began 00 -> 01 for the cartridge's 03 -> 04 and every action in it landed a frame or two apart. field.c: C2/9503's fill; menu.c: the amounts' pass C2/8ECC and its operand `$0DBF` (C2/B17F an item, C2/B469 a tech); (2) no idle visit while the handler is in its counter loop C1/8671-881C (f88218-88228: the port's enemies' poses flickered). Warps: six load fade-ins (f2144, f2737, f74919, f76414, f76782, f87446), five fight exits (f17687, f27407, f65411, f99777, f108858: `$95D5` -> 80), four fights' first windows (f19508, f52421, f124778, f132672: `$95D5` -> 02) |
| 119 elevator + 120 scouts (graded joined: 120 starts inside a fight the port cannot load) | DIFFERENT | with the fixes: SYNC-ONLY, 5 warps [f2025+1 f16004-1 f39463+1 f39703-1 f68108+1], end regions same | **FIXED (six port bugs), then timing**: (1) the armed fade reads `$0119` (C0/1F24; a stale copy started the fade at 03, a load 40 frames early); (2) the bounds `$1D1A-1D` before the init (a pan 15 frames short, loc 1A0); (3) a menu's return stores the stash's WORDS (C0/1A6F-1A97: after the Form exchange Lucca's object stood at `$1886` = 0DF0 for 0DFF and the hand-off at f15560 came a frame early); (4)-(6) the PC pose machine in loc 1A0's fight (ids 59 + 6D x3): C1/49FF turns a PC to its target as a physical opens (Lucca shot facing the wrong way), the NMI's stepper runs before the walk dispatch (a re-aim reads the feet of its own frame), and the action close's scan C1/2F97 is whole (a new icon restarts the window). The port's machine ran in another phase, so after the three Thrashers died resolver 17 read another seat's stale `$9873`, enemy 59's counter held a condition the cartridge fails and drew once more on `$26`; `$29AD` came back 12 for 11, the scouts' crit stream `$B3E6` started one entry on and Lucca's last shot was a crit the cartridge has not (the old warps f33341+2 and f34737+1; battle_pc_physical_script.md sec. 6). Pinned: leg-window-menu-return-vs-cartridge, leg-window-fight-poses-vs-cartridge. Warps: f2025 a fight's first window, f16004 / f39703 / f68108 load fade-ins (`$0119` 00 -> 01), f39463 a fight exit (`$95D5` -> 80) |
| 122 golem twins, lavos | DIFFERENT (story `$7F:00FD`) | SYNC-ONLY, 7 warps [f3221+1 f60598+1 f70289+1 f70774+2 f77703-1 f82387-1 f107745+2], end regions same (the same list on the final build, 2026-11-11) | **fixed, then timing**: op 9A is one step of its fourth byte (C0/4FEA; `$7F:00FD` holds obj 19's row). The two control hand-offs f70289+1 / f70774+2 are loc 1A7's cutscene after a song upload: both sides reach obj 0's `EA 09` on f66966 (script 0631) and go on at f67005 on the cartridge, f67004 on the port -- the upload's pace in C7, the 2026-11-07 class. From there the scene runs a frame early against the pad, and each dialogue the pilot's A closes resumes on its caller's 4-frame cadence, a frame early or three late: obj 20's `BB A6` box 108 frames for the port's 112 and the `04 26 44` call after it 136 for 132, `BB A8` 240 / 244; the next upload `EA 0D` (f69965) takes 22 frames for 24; the hand-offs land +1 and +2. The same ops in the same order, the cadence counters `$1000-$103F` equal after 1A7's load (f65960 on). Other warps: a fight's first window (f3221) and load fade-ins |
| 118 ocean palace return | DIFFERENT (ctrl) | with the fixes, and the `$01F8` cursor put back at f35198 / f39424 (room 199's shots are rolls the play clock moved: the 2026-11-07 class): SYNC-ONLY, 7 warps [f7553+1 f8346+1 f13682+2 f27600-1 f39471-1 f46146+1 f46773-1], end regions same | **FIXED (three port bugs), then timing**: (1) an object's tile past the coordinate's wrap: the move ops read the mover's own tile from the position's high BYTE (`$1801,X` / `$1881,X` = FF past the left edge), so room 199's two hazards, paused by a fight at `$1816` = FF2B, fly LEFT across the whole 256-tile coordinate (about 1190 frames) before they arrive; the port took the tile from its unwrapped pixel position, aimed right and arrived at once, and the leg's next fight paid its gold at f45633 for the cartridge's f45479 (ct_vm.c vmTileByte: C0/4F7C, 50B9, 5006, 5144, 51C8, 5237, op 21, the draw window A947, the AA07 clamp); (2) the arrival snap C0/305D tests the position's low byte only; (3) ops 02 / 03 / 04 store the callee's pointer in `$1180,X` themselves (C0/6027, 60F0, 618C). Pinned: leg-window-hazard-wrap-vs-cartridge (f35190 + 5510, 1335 steps, 0 differing). Warps: f7553 a world load (1F5, the walker's first move), f8346 / f13682 / f46773 load fade-ins (`$0119` 00 -> 01), f27600 a fight's first window (the boot's pace), f39471 / f46146 fight exits (`$95D5` -> 80 at f39419 / f46101, control back 52 / 45 frames later) **Re-measured 2026-11-11** (the lead's visit in its slot of the object pass, disasm/notes/ow_event_cells.md sec. 5): SYNC-ONLY after 4 warps [f8346+1 f39471-1 f45479-1 f46773-1], end regions same, without putting the cursor back. The world load's f7553+1 ('the walker's first move') was not the load clock: the port's lead read the pad a frame after the map opened, a port bug, fixed. The end picture stays whole-screen (54016 px for 57344): the cut is inside loc 19B's load ramp. |

| 123 last village, blackbird | GAMEPLAY-SAME | -- | **FIXED (port bug), the pinned cmp SAME (0 px)**: the lead is drawn with ITS character's sheet. The host draws the lead apart from the VM's actors and used sprite 0 -- Crono's sheet and anim set -- with the lead object's frame number and palette row; from Crono's fall to his return the lead is another character's object (`$0197` = 04, `$1101+4` = 01: Marle) and the port showed Crono's frame of the same number in her colours (a spiky blond figure facing the camera; legs 132 / 136: 390 / 395 px, the whole sprite; the same on a real battery save, jackie-saves-census's ch23). field.c takes the lead object's own sprite (field_sprite_prio_and_player_gate.md sec. 7) |
| 124 blackbird decks | GAMEPLAY-SAME | -- | fixed with 123. The pinned cmp reads DIFFERENT since 2026-11-12 (end picture 14 px at +0): a light's colour cycle 19 frames out of step from the leg's first load -- the SEED, see "Seeds cut inside a blocking loop" below |
| 125 blackbird wing | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11; 312 px at +0): the party has just come into loc 1DE, its three members on one pixel, and the cartridge draws the third (Ayla) in front where the port drew the lead (Marle). C0/A810's party arm closes the loop itself and ends on `A88C RTS`: with the room's last object a party member the party tail (A846-A867) never runs, so the draw list keeps the loop's order -- bucket $66's chain 5, 2, 1 on the cartridge, 1, 2, 5 in the port (disasm/notes/field_draw_list_order.md sec. 6). The pinned cmp is SAME (0 px); `field-picture-party-stack-order-vs-cartridge` pins it |
| 126 wing, dalton | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11; 275 px at -2, all of it Ayla): not the "four-frame cycle two frames off the lag" of the first reading -- over the 67 frames around the leg's end the port never drew the cartridge's pose, at any camera shift. A frame's chip word carries an 11-bit tile index (the anim drain's `AND #07FF`, C0/E687 / C0/E534); the asset extractor read ten bits and capped a character's pack at 1024 tiles. Ayla's pack has 1120 and her frames 1D / 1E (29 frames in all) use tiles $400-$45F, drawn from the tiles 1024 below (disasm/notes/sprite_chip_tile_index.md). The pinned cmp is SAME (0 px); `playthrough-leg-126-ayla-frames-vs-cartridge` and `sprite-pack-tile-index-is-11-bits` pin it |
| 127 winged epoch, 179 | GAMEPLAY-DIFFERENT (the port's end dump reads zeros) | SYNC-ONLY, 6 warps [f38+4 f1028+2 f17566+2 f20680-1 f21021+1 f32041+1], end regions same | **timing**: f38 is the leg's cut -- the route cuts it inside a walk (Down held from its first frame), the port's keys start a frame later, the lead walks a step behind from f1 (`$1802` 09C0 for 09D0) and control is taken four frames late; f1028 the fight's first window (`$95D5` -> 02); f17566 / f20680 / f21021 load fade-ins; f32041 a fight exit (`$95D5` -> 80). Graded again 2026-12-25: "The verdicts on legs that begin with a button held" |
| 129 north cape | GAMEPLAY-SAME | -- | fixed with 123: the pinned cmp SAME (0 px at -3) |
| 130 black omen, gaspar | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11, found from 134; 1845 px): what was read here as "the End of Time's backdrop streaks, an animation's phase" was the window wave on BG3, missing in the port (disasm/notes/field_bg3_wave_and_obj_under_bg.md). The pinned cmp is SAME (0 px) |
| 131 c. trigger | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11; 3772 px, not "an animation's phase"): (1) the BG3 visit's camera deltas are the WRAM words `$1BF1` / `$1BF3` (a pixel off each way after the Epoch sets down; `leg-window-world-entry-bg3-vs-cartridge`); (2) the map's dust / mist is BG3 under a per-line H table that HDMA reads from RAM while the picture is drawn: its words are the running pass's (the rest of the camera is the NMI's latch) and a word is the NEXT line's; the port drew the latched table a word late (disasm/notes/ow_bg3_animator.md, its last section). The pinned cmp is SAME (0 px); `playthrough-leg-131-map-dust-line-table-vs-cartridge` pins it |
| 132 keeper's dome | GAMEPLAY-SAME | -- | fixed with 123: the pinned cmp SAME (0 px) |
| 133 clone | GAMEPLAY-SAME | -- | fixed with 131 (3744 px, the 2300 A.D. map's dust): the pinned cmp SAME (0 px) |
| 134 death peak, wind | GAMEPLAY-SAME | -- | **picture FIXED** (2026-11-11; 19440 px at -2): three mechanisms the port lacked (disasm/notes/field_bg3_wave_and_obj_under_bg.md). (1) BG3's scroll is HDMA channel 3's, a line at a time: the snow waves +-5 px over 16 lines, picture row r on transfer r - 1; (2) the wave's phase `$1DFB` moves four a pixel with BG3's vertical committers (C0/9721 / C0/975F) -- that, not a load's length, was the "scroll counters a frame apart" of the first reading; (3) loc 0F6 is TM 17, TS 13, CGWSEL 02, CGADSUB 44 under BGMODE 09: the snow's priority-1 pixels are above every OBJ and half-add the sprite under them, their sub pixel. From this leg's end state, idle, the port's picture is the cartridge's to the pixel at +12, +40 and +133 frames; the pinned cmp is SAME (0 px), `field-picture-death-peak-snow-vs-cartridge` pins it |
| 135 death peak, 0F6 | GAMEPLAY-SAME | -- | fixed with 134 (20626 px at -2): the pinned cmp SAME (0 px) |
| 136 death peak, terrace | GAMEPLAY-SAME | -- | fixed with 123: the pinned cmp SAME (0 px) |
| 137 lavos spawns, summit | GAMEPLAY-DIFFERENT (story `$7F:0000` D5 / D4: with the unwarped pad the port does not win the summit's fight) | SYNC-ONLY, 11 warps [f19158-1 f23752+1 f25722-1 f26719-1 f35413+1 f35504-1 f42386+2 f46014-1 f47727-1 f56464+1 f70396+1], end regions same | **timing**: five fight exits (`$95D5` -> 80: f19158, f23752, f25722, f35413, f42386) and the hand-back 91 frames after the fourth, which takes its frame back (f35504, control 00 -> 01); two fights' first windows (`$95D5` -> 02: f26719, f47727); three load fade-ins (`$0119` 00 -> 01: f46014, f56464, f70396). Every class is one the rules accept |

**Open, in route order** (2026-11-11; 24-137 closed above as timing or fixed, but for what is named here):
none on the map (67 closed 2026-11-11: the lead's init in the spawn pass). The warp lists of
107, 116 and 118 were measured before the pose-machine fixes of 2026-11-11; their pinned cmp lines are the final
build's. 95's end picture is read (its row: the idle blink, a roll the clock moved). 104 and 122, read 2026-11-11: with
the route's unwarped pad the port's party is wiped in the leg's boss fight and the game goes back to the title -- 104: two
members at 0 HP from f77957, `$2980-82` = 80 80 80 at f78352 (the Black Tyrano; the cartridge wins and changes the party at
f89037); 122: all three at 0 HP at f17558, `$0100` = 0000 at f18084 (the Golem Twins). The end picture is then the New
Game's name screen against the cartridge's room: whole-screen at every lag, and the `port: end dump missed` of their rows.
Re-anchored on the cartridge's events (tools/playthrough_align.py) both are SYNC-ONLY with the end regions same: the keys
after a fight's first window land a frame or two off and the commands with them. Their end states draw the cartridge's
picture (the one-state sweep: 0 px).

**109 / 113 / 114, re-read 2026-11-12: their 4-18 frame early exits were a PORT BUG, not the lattice.** The exit
routine's head CD/03B4 (`LDA $2A21 / BPL / LDA $2A1F / AND #BF / STA $2A1F`) gives up "the field's music plays through"
when the fight carries `$2A21` bit 7, so those fights fade, wait fifteen frames and poll like any other; the port's
exit began at the next test and left without the fade (disasm/notes/battle_exit_fade_poll.md sec. 6; battle.c;
`leg-window-fight-exit-kept-music-vs-cartridge`). With it 113's exits are -1 / +2 / +2 / -2 and 114's -1 / -1 / 0 / 0 /
0 / +2: the lattice. Both legs stay DIFFERENT -- the unwarped pad meets their last long fight on other frames (113's
end picture goes 549 px -> 54016 px: the old one had the early exits cancelling) -- and 59 (Heckran) stays SAME, its end
picture a frame nearer (port -2 for -3). The rows above keep their first reading.

**A lesson of 134 for every "timing (picture only)" above:** six legs filed as timing on a GAMEPLAY-SAME grade (64, 76,
96, 106, 115, 130) were picture bugs of one mechanism, found only when it was fixed for another leg. A leg's end
picture is graded after its whole pad, so it cannot tell a draw bug from a frame of lag; `tools/field_picture_cmp.py`
can (both sides from ONE cartridge state, an idle pad: any pixel apart is the drawing). Every end state of the route is
to be put through it before a picture difference is called timing again.

**The one-state sweep (2026-11-11).** Every end state of the route, both sides seeded from it, 40 idle frames
(scratch `picsweep.py`, kept in build/_pt77/scratch_tools; results build/_pt77/picsweepAK and picsweepAL): 116 of 138
at 0 px with the fixes above. It found 87 / 88 (the same count at every lag: a draw bug). What is left, by what the
pictures show -- none of it a leg closed above, all of it still to be taken one by one:

- **A seed inside the load's brightness ramp** (118 `$0119` = 04, 120 = 04, 121 = 08, with `$0118` clear): C0/2848 is a
  loop inside the load (`INC $19 / JSR C0/881E / JSR C0/00BF / JSR C0/EC60 / CMP #0F / BMI`), CPU state a WRAM seed does
  not carry, so the seeded port stays dark. A limit of the harness, not of the game -- and the reason 118-120's pinned
  end pictures are whole-screen.
- **A seed on the overworld** (03, 67, 68, 131, 133): the sea's / the dust's phase is not the cartridge's after a seed;
  a leg that walks onto the map itself ends on the cartridge's picture (03's own cmp: 0 px).
- **Tiles a script drew** (124 loc 175, 53 loc 0EB): the seeded port shows the room without them; the legs' own cmp
  lines are SAME.
- **An object's sprite after a seed** (55, Spekkio's room): the seeded port keeps the sprite its own load picked before
  the seed (the script chooses the form by the party's level); the cartridge's is the id the loader stored at `$1101,X`
  (C0/448A op 0x81, C0/4564 op 0x82). The leg's own cmp is SAME. A limit of the seed.
- **A seed in mid-motion** (86, 126, 135; 02's cat, whose walk ticket `$1A00` is half spent): the step in flight is not
  resumed the same way. 86's own 117 px are the lead one step apart at the leg's cut.
- **Mt. Woe** (109 loc 188, 111 loc 189): the fog's layer sits elsewhere after a seed (its rebuilt-layer origin is not in
  the WRAM); 111's own cmp is SAME.
- **Read since** (2026-11-11): 100 (loc 130), 114 (loc 191) and 119 (loc 1A0) end with the cartridge's brightness at 0
  (`ct.exe --ppuregs` on the end state): the leg's cut is the first frame of the load's ramp, the class of 118-121
  above. 91's light discs show in the seeded port only (the leg's own cmp is SAME). 131 and 133 were the 2300 A.D.
  map's dust, a draw bug, fixed (their rows).

**The mid-leg sweep (2026-11-11).** The same question asked INSIDE the legs: the cartridge's state every 1500 frames
of each leg (cut in one pass), both sides from it for 24 frames, the pictures compared (scratch `s12_midsweep.py`,
`s12_midone.py` for one state; build/_pt77/scratch_tools, results build/_pt77/midsweep3). Two things about the harness
first:

- Both sides must go on with the LEG'S OWN pad, and the port's first key must be the leg's pad frame before the cut
  (the port's keys are the cartridge's one frame later). With an idle pad the port lets a held direction go a frame
  early and every state cut inside a step shows a static 280-350 px: the "seed in mid-motion" class of the one-state
  sweep above was this artefact (30 f3000 and 21 f1500: 280 / 322 px idle, 0 px with their own pad).
- Only FREE-ROAM states say anything: the player in control (`$011F` != 0) and no fight (`$95D5` = 80). A state inside
  a cutscene, a dialogue's opening or a fight's boot holds CPU state the seeded port does not resume -- it runs ahead
  (leg 65 f76500: the port is in the fight 36 frames before the cartridge) or types the page again.

344 states compared (every state up to leg 99, before the free-roam filter went in; free-roam states only from leg
100 on), 204 at 0 px. Up to leg 99 what differed was a dialogue being typed, a fight or its boot, a shop, tiles a
script drew (33 f4500, loc 047) or a palette effect in flight (31 f1500's stained glass) -- the seed's limits above.
From leg 100 on, by what the pictures show:

- **A port bug, fixed:** leg 122 f61500, loc 19F -- the fixed colour's math over the map with no colour window (op
  0xF1's fade; 49,965 px; disasm/notes/field_quad_window.md, its last section;
  `field-picture-fixed-colour-over-the-map-vs-cartridge`).
- A cut on the first frames of a load's brightness ramp (the port stays black): 100 f43500, 116 f132000, 117 f4500,
  122 f1500, 124 f27000 (`$0119` = 00 at the cut), 127 f21000.
- A text box open in free roam: 101 f6000.
- A map a script drew: 125 f4500 / f6000 (loc 170, the Blackbird's corridors).
- The lead on a ladder, mirrored (125 f70500 / f72000, loc 1BB, 200 px): the host's own copy of the lead's facing and
  tile mode is not the seed's. The port's OWN run of leg 125 cut at f70524 draws her as the cartridge does.
- Death Peak's snow (134 f15000, 137 f24000): the layer's position is not the seed's; the legs' own end pictures on
  those rooms are 0 px.
- **A port bug, fixed (2026-11-12) -- not a seed limit:** leg 86 f16500, loc 0A3, the mountain's cutscene (`$011F` = 0;
  found before the free-roam filter). BG2 stands at hscroll -16 there (the script's offset, 80 px behind BG1), so the
  screen's left 16 px show columns 62-63 of BG2's 64-column tilemap. The cartridge shows what the tilemap HOLDS: the
  map's chip columns 9 and 8 (row 24: `5945 5944`), which the camera's left-edge builder C0/83E5 wrote there on leg
  frames 16431-16446 -- BG2's and BG3's edge builders read the CAMERA's window -- where the port drew the map's wrap
  (`5947 5946`). 269 px. The port now keeps the field's tilemaps as the ROM writes them and draws from them where they
  are not the map's (disasm/notes/field_bg_tilemap.md sec. 7; `field-ring-camera-columns-vs-cartridge`, 0 px).
  (This bullet first said the columns were leftovers of an earlier room, from a `--teleport` test that only showed
  the room's LOAD does not write them. The frame-by-frame VRAM dumps showed the streamer does.)

## Seeds cut inside a blocking loop (2026-11-12)

A per-leg run seeds the port from the cartridge's WRAM at the leg's cut. Where the cut lands inside a loop the
cartridge's main thread does not leave -- a fact of the program counter, in no WRAM byte -- the port's main loop runs
from the first frame and the leg is off before it begins. Found with the whole-run picture audit:

- **The load's fade-in, C0/2848** (`$0119` rising, the state's first frame writes it at C0:284F): legs 106, 119, 121,
  122. HANDLED: tools/playthrough.py `seed_in_load_fade` asks the cartridge and the port goes on with the ramp
  (CT_SEED_LOADFADE; check `leg-window-seed-inside-the-load-fade-vs-cartridge`). Leg 121's pictures were ~24000 px
  off on every sample; leg 119's end picture went from 54009 to 10829 px (its elevator fight still goes another way).
- **The exit's fade-out before a load, C0/0C99** (`$0119` falling): leg 124 (0B at the cut; the cartridge fades to
  f10, loads, and the new room's colour-slot record 0 is armed at f31; the port loads at once and arms it at f12).
  NOT handled. It showed when the effect lock began to park the bit-7 records as D1/F426 does
  (battle_effect_lock_park.md): until then the record ran 200 frames through the leg's two locks in the port and the
  19 frames were hidden by the cycle's length. The leg's cmp is DIFFERENT by its end picture alone, 14 px (the light at
  x 192-197, y 191-195); its sequences are the cartridge's.
- **Mid-walk** (leg 127, Down held on a slope at the cut): the port's first frame moves otherwise, every later one is a
  frame behind, and the room's rotating tile checks fire its cutscene at f42 for the cartridge's f38. NOT handled (the
  leg's first key should be the pad frame before the cut, as tools/leg_window_cmp.py port_keys does).
- **Inside a fight** (leg 120): the port cannot be seeded there at all.

None of these is the game: a continuous run (tools: build/_pt77/chain5.py) never starts inside them.

## What a load a few frames short does downstream (2026-11-12, the picture re-audit)

The whole-run picture audit after the day's fixes (7351 samples: 3419 differing before, 2398 after; 47 legs better) had
two legs with MORE differing samples. Both are the load clock's class (a room's load a few frames short in the port),
carried on by mechanisms that quantise time:

- **Leg 78, the fight of loc 11D.** The room loads at f760 for the cartridge's f763; the enemies' field walks run those
  three frames more, and at the transfer (f1233, C0/0616's records) the second enemy stands one pixel lower (`$29CE` 0F
  for 0E -> its foot `$1D27` 7F for 7E). Its mode-1 walk never reaches its spot, so C1/3833's `INC $9829,X` -- the
  arrival latch C1/84B8 tests (`LDA $9826,X / BEQ`: no turn) -- does not come, and the fight's fourth action is another
  combatant's (the cartridge's f1957, the port's f2094). Three actions in, everything was a frame apart.
- **Leg 130, loc 1A7's cutscene.** The controller's first op runs at f2164 for the cartridge's f2167 (f2163 before
  c834524: the load function's waits). From there: the text boxes close on the pad's own A but on a two-frame lattice
  from their opening (144 frames on the cartridge, 148 in the port, both even); a call that waits on an object with a
  three-frame visit divisor (`$1000,X` counting 3-2-1: obj 22, `04 2C 69`) takes 6 frames or 4 by the phase; and the
  two `EB 20 00 / ED` fades end on the SPC's lattice, two frames later each. The room's exit went from the cartridge's
  f4349 + 2 to + 5. The song command `EA 3A` after `04 2C 58` shows its own address in `$1180` for the upload's seven
  frames in the port only: the cartridge stores the address when the object yields, after the JSL.
- **Leg 91, DIFFERENT by its end picture since 2026-11-13 (120 px, the room's animated tiles).** With the tile animation's
  run counter exact across fights and loads (field_bg_anim.md), legs 07, 48, 83 and 86 lost their end-picture differences
  and this one gained one: loc 0A9's load is a frame longer in the port (the counter resumes on f287 for the cartridge's
  f286), so the field's `$0153` runs on the other phase, and at the fight's transfer (f2388) the cartridge has the bit
  clear on the frame the fight is called in and set on the module's tick 1 -- steps on f2387, f2389, f2391, an even
  cadence through the transfer -- while the port has it set on the transfer's frame: f2386, f2388, f2391. One run behind
  from there. Before, the port ran no step on the transfer's frame at all and the two errors cancelled on this leg.

- **Leg 26 (SAME), a fight's exit a frame early (2026-11-14, the picture audit's 37 samples).** The first fight's return
  lands on f4687 in the port for the cartridge's f4688 (`$0117` 01 -> 00, `$0118` -> 01: the battle exit's lattice,
  closed 2026-11-07), and from there the field runs a frame ahead: `$0153` on the other phase. Two quantised mechanisms
  carry it into the pictures. The next fight stages its second enemy one pixel lower (record `$29BF + 5 * 12` fineY 0C
  for 0B; its foot `$1D2B` 5C for 5B), a knight drawn one line down for the whole fight (~470 px a picture,
  f5000-f6400). And loc 0C6's camera pan, which steps on the phase, starts a frame late (`$1D8D` one count behind from
  f7414) and stops on the cartridge's own frame, a step short: `$1D0E` 0B where the cartridge's is 0A from f7550 -- the
  room one line off (s20_shift: dy -1) until the next move (16000-26000 px, f7550-f9900). Every object position is the
  cartridge's on f4600 and f4686; nothing else was found to differ.
- **Leg 134 (SAME), Death Peak's walkers (2026-11-15).** Every field load of the leg ends a frame or more early in the
  port (the load clock, closed 2026-10-13), so the play clock `$0400` runs ahead: +1 frame from 0F4's load (the clock
  resumes on f64 for the cartridge's f65), +3 by 0F5's (f16266: 2A05 for 2705). C0/0C70 seeds the field's RNG cursor
  `$01F8` from the clock at each load -- the cursor is the clock's low byte on both sides (cartridge 1A at clock 1A36, the
  port 1B at 1B36; 27 / 2A at 0F5) -- so the room's wandering enemies take other rolls: the same walkers on other paths
  (400-1200 px a picture f16200-f21000, the audit's 39 samples). The user's 2026-11-07 class: a random roll moved by a
  timing artefact.
- **Leg 130 (SAME), the rest of the picture audit (2026-11-15).** Fixed: the naming screen's arrows over a full name
  (C2/E34A, f9500-f10800) and four differences of the exchange after it (the entry fade from the resume's brightness, the
  pose request on P, the hands' order, the live close: disasm/notes/menu2_form_screen.md, the 2026-11-15 section). Timing,
  carried: loc 1A7's cutscene starts a frame or more off (above); the port enters loc 1D0 on f4724 for the cartridge's
  f4719, the scene there runs on the pad's A presses and its exit lands on f5304 for f5305, and the port stays a frame
  ahead through 071 and into 1AC (its
  load f5854 for f5855, the same 33 frames on both sides). In 1AC object 7 runs every fourth frame (`$100E` 4-3-2-1) and
  waits for the lead's walk; its visits fall a frame earlier in the port (f8350 for f8351), so the condition the walk makes
  true between them is seen a visit later: its `E3 00` (C0/3C0D, `$011F` = 0) on f8362 for f8359, the camera three lines
  further down for the rest of the scene (`$1D0E`/`$1D96`; 19000 px a picture, f8360-f9000). After the exchange the close's
  song handshakes end a frame early (the SPC/C7 pace, closed 2026-11-07) and the field resumes on f11798 for f11799; the
  same lattice moves the camera again (f11900-f12050) and the followers by a pixel or two after it.
- **Leg 104 (DIFFERENT), the port's party falls (re-read 2026-11-15).** Without the cartridge's play clock and cursor put
  back, the port reaches loc 12D at f42503 for the cartridge's f41847 and the Black Tyrano fight takes other rolls (the
  2026-11-07 class): the party's HP reaches 0 on f77957, the game restarts (loc 000 on f78352, the load shell `C8 41` on
  f78817, New Game and Crono's naming `C8 C0` on f78853) and the leg's pad types into that screen. So the pinned end picture
  is the naming screen against the cartridge's field in loc 133; it moved by the naming arrows' fix (53929 -> 53927 px).
  The verdict with the clock and cursor put back is the row above (SYNC-ONLY).
- **Leg 92 (DIFFERENT, timing), the picture audit (2026-11-15).** Fixed: the Flea? fight (f32800-f33600, 6144 px and
  632 px a picture): her death counter's name box comes before Crono's tech's effect teardown, which runs inside the
  counter's open, and the relisted fallen enemy is drawn as the combatant (disasm/notes/battle_counter_gating.md sec. 9).
  Timing: the torches' 116 px samples (f26400-f117000) are the tile animation's run counter `$051D` one run behind from
  loc 0A6's load (the counter resumes on f1297 for the cartridge's f1296: the load clock, the f1295+1 warp above), the
  room's flames a step apart wherever they stand.
- **Leg 49 (SAME), loc 0E2's fades (2026-11-15).** The leg's picture audit samples f9000-f11100 (7000-35635 px, whole
  frames) are fade levels two frames apart. Loc 0E2's load ends a frame off in the port (its ramp starts f657 for the
  cartridge's f656: the load clock); from there the scene's script runs off the cartridge's frames (the `$0117` 0001
  of f5360 lands on f5364), its text boxes open two frames early (`$0127` growing from f8033 for f8035) though they close on the pad's own A on both sides (f8088), and
  the op after each box, the `$0117` = 80 fade, lands two frames early (f8103 for f8105, f8294 / f8296, f8485 / f8487,
  f8804 / f8806); Robo's naming screen (`C8 C3`) fades out from f11061 for f11063 and in from f11094 for f11096.
- **Leg 35 (SAME), the Dragon Tank fight a frame off (2026-11-15).** The fight starts on f1705 on both sides (`$0117`
  0100), but the port's first idle iteration comes a frame early (`$993A` 01 on f1728 for the cartridge's f1729: the
  boot's pace, as legs 109 / 118). The menu pass then runs a frame ahead of the cartridge's, so the pad's A of f1809 is
  seen on f1813 for f1810, and the command commits on f1837 for f1834; in those three frames the tank's own turn comes
  due, and its message (`CD/0295`, id 02) plays before Crono's action in the port (the action opens on f1856 for
  f1838). From there the ATB timers run apart (Lucca's 1C for 1E at f11857), the turns land a few frames apart and the
  Grinder's wheel stands in other poses (200 px a picture in the audit's 39 samples).
- **The harness's held keys (2026-11-15).** The route's pad has 26 places in 11 legs (14, 16, 17, 23, 25, 27, 42, 45, 46, 50,
  51) where one key fills two consecutive segments (`100:2,100:2`). The cartridge's --btnscript holds it with no release:
  one press. The port's --walkscript raised the key's edge again on the second token: a phantom press. Leg 17 shows it: the
  second A probed obj 21 while the queen's box was closing (f2891) and its scene ran forty frames early, where the
  cartridge activates it on the next real A (f2931). The H tokens now raise an edge only for a key the token before did
  not hold (field.c), and leg 17 is 0 px from f2100 to f6300.
- **Leg 94, the Juggler's number (2026-11-15).** Crono's tech on the Juggler (cmb 7, f9561): the cartridge's "147" stands
  32 lines above its foot (C1/5B5E: `$A00A` 01 from bit 5 of E4/F604 + id*10, offset `$971A` E0); the port rose it from
  the foot, under the battle window. battle.c stages the record's flag and offsets and battlePopupOrigin takes C1/5B4D's
  branch: f9560-f9630 0 px, and the audit's f10800-f16200 / f24300 / f24900 (the fight's other numbers on it) 0 px too.
- **Leg 94, the barrier's statues (2026-11-15).** The first fight's epilogue marks objs 16 / 17 removed (`$1A81` 0, the
  `$1000` pause); a script undoes both (op 0x0C, op 0x90 on f18867) and the cartridge draws them rising from the pits.
  The port's removal also set `dead`, so they stayed off the screen (1199 px on f18900); ct_vm.c now writes only the
  two bytes and f18860-f18960 is 0 px.
- **Leg 94 f32386-f32440, timing (2026-11-15).** The next fight's slot 0 (cmb 3, field obj 14) is staged with pose 0B
  on the cartridge and 0A in the port (371 px, static). C0/05EB copies the object's `$0F01` on f32343; the cartridge's
  drain committed 0B on f32342. The port's obj 14 animates three frames behind: its function starts with the call
  obj 11 makes on f32228 on both sides, but its cadence countdown `$1001,X` expires on f32231 in the port and on f32228
  on the cartridge -- every object's cadence in the room is one frame ahead in the port since the previous fight's exit
  (the field returns on f30754 in the port, f30755 on the cartridge), the battle exit's release of the 2026-11-07
  timing class. Carried as timing.
- **Leg 90 (castle wings), the candles' flames (2026-11-15).** The picture audit's 116 px samples (f3600, f3700, f4200,
  f4300; 0 px between) are the flames' tile animation a step apart: loc 0AB's load begins on f574 on both sides and the
  run counter `$051D` resumes on f614 on the cartridge, f616 in the port (the load clock, closed 2026-10-13), one run
  behind from there. Timing.
- **Leg 137, the summit's fight (2026-11-15).** Two picture bugs: action 84's purple disc (BG3 in front, the sprites
  alone on the sub screen and added into it, f4585-f4715, up to 6353 px) was not drawn, and slot 0's corpse showed its
  dither level whole where the cartridge ships it packet by packet (33-44 px, f8972-f9100). Both fixed (battle.c
  battleFxSubObjOnly, fight_sprites_fx.c battleDissolveBlitCells); the leg's audit samples f4400-f9300 are 0 px at the fight's lag.
- **Leg 91, the enemy's afterimage (2026-11-15).** The picture audit's f62700-f92100 samples (103-1005 px) are cmb 3's jump
  in action 7B: the cartridge draws four afterimage copies behind it (`A4`, CF/E92C), the port drew them for PCs only.
  Fixed (fight_enemies.c battleEnemyTrail): f69860-f69970 is 0 px but for the record/draw coincidence frames (every sixth, up to
  415 px, open in battle_afterimage.md) and the landing (f69962-f69970, 197 px, not yet read).
- **Leg 95, Magus's shadow in palette 5 (2026-11-15).** During action 9F `$9F46` bit 3 is set (CD/1B8B) and the
  shadow's attribute is 3A: palette 5's colour 15 on the cartridge (f14400, 58 px). The port drew it in palette 1 only;
  fixed (fight_figures.c battleShadowRender). The leg's f14300 (10 px), f15400 (799 px), f16100 (1 px), f17100 (3 px) and
  f17400 (489 px) are other, not yet read.
- **Leg 93 f38400-f38700, open (2026-11-15).** The target hand at (184-199, 33-44) is dimmed on the cartridge: lines
  33-160 run TM 17 TS 13 CGADSUB 44 (BG3 math, half, the sub screen added) with BG3 at map $7000 / chr $5000 -- the
  room's BG3 layer, in front of the sprites (BGMODE bit 3) -- so the hand shows as (BG3 + hand) / 2. The battle's effect
  compositor keeps BG3's map at $7C00 only (battleFxBg3PixelP returns 0 below it) and BG3's characters as the effect's
  sheets, so the port has no BG3 there and draws the hand whole (128 px). Needs the field's BG3 map and characters
  carried into the fight; not done.
- **Leg 29, the ball's re-drawn victim (2026-11-15).** The ball chose Lucca on f1422 and acted after she fell: the
  cartridge's re-draw C1/8DE4 gives Marle and stores her in `$AD8E`, `$AECC` and the mask `$AE95` (C1/8DF7-8DFF), so the
  script's target `$A017` is 02. The port hit Marle but left the mask on Lucca and the ball rolled to her; the fight
  went another way (f1724-f5400, 260-1700 px). Fixed (battle.c, the C1/8DE4 arm): f1800-f6600 is 0 px. Open: f1660
  (one frame, Lucca standing in the port, 503 px: her fall's pose shows the previous pose's tiles a frame in the
  port). Timing: f7500 (319 px) and the gate's swirl from f8400 (2300-2900 px, a palette step apart) -- the fight's exit
  lands a frame early in the port (`$0117` 00 on f6722 for the cartridge's f6723, the 2026-11-07 class) and the room's
  animations keep the offset.
- **Leg 58 (heckran cave), timing (2026-11-14).** The cave's torch a step off (f3300-f11400, 63-150 px): the field's tile
  animation (`$051D` / `$0530`) is a step ahead in the port from f3012 -- right after a fight's return the cartridge's
  main loop is parked two frames by the exit's sound handshake (the SPC fade lattice class, closed 2026-11-07).
- **Leg 74, the fight's boot (2026-11-15), open.** The fight from f589 opens on four reptites at the same foot Y; on the
  cartridge the OAM mirror stops changing when the fight begins (f588, no writer -- the field's last OAM stands) and
  the boot's pictures (f590-f640) show the field's order, cmb 6 in front of 5, 4, 3 (OAM 28-43). The port draws the
  boot with the compose's sort (CF/E87B, a tie keeps the lower object in front: 3, 4, 5, 6) -- 162 px a picture until
  the compose takes over. Needs the frame the cartridge's compose first writes the mirror and the field draw list's
  order for ties; not done. Also open: f2700 / f3000 (Ayla's pose, 246-734 px at both lags).
- **Leg 117 (Kajar), 2026-11-15.** The audit's samples f26100-f32700 are 0 px at the fight's lag with the current tree.
- **Leg 30 (the trial), open (2026-11-15).** From f3300 the scene's pictures differ in many places (99-4449 px at the
  field's lag), and from f4800 the guards stand in another arrangement (757 px on f5100, no port frame within +-20
  matches): a walk that ends elsewhere, not a shift in time. Not triaged.
- **Leg 56 (Medina's gate, loc 1D1), open (2026-11-15).** From the leg's first frames the cartridge draws a white
  furry creature at (104-136, 55-101) where the port draws another sprite (505-623 px, f30-f1200). The seed has obj 10
  at tile (7,9) with `$1100` 06 and `$1101` E1; whether the port's seeded actor takes another sprite (the prescan's,
  not the capture's -- the audit's known seeding gap) or the game draws another is not yet read.
- **Leg 82 (Nizbel), the room a line off (2026-11-15), timing.** The fight from f2214 ends on f28853 in the port for
  the cartridge's f28852 (`$0117` 0001; the 2026-11-07 class), so the field's `$0153` runs on the other phase and the
  cutscene's camera pan stops a step short: the room is one line off (s20_shift dy +1: 0 px) through f28960-f29040
  (25000-33000 px), the leg's f29100 / f30300 / f30600 samples with it.
- **Leg 82, inside the Nizbel fight (2026-11-15).** The arena's torches are a step apart (23-28 px, two frames in four:
  the tile animation's phase, the load clock class). Open: f14399-f14400 (430 px), Ayla's landing from a jump drawn
  differently for two frames while `$1D24`, `$A4B0` and the pose `$9908` are the cartridge's frame for frame.
- **Leg 110 (Mt. Woe), the run-off's gauge (2026-11-15).** Fixed: the run-off's end reloaded seat 0's ATB (42 / 42) where
  the cartridge's stays 00 / 01 (the flee leaves through C1/8212, not C1/BCE1): the exit's pictures showed the gauge
  empty (224 px, f21000). Open: f26100 (10480 px at both lags), f15300.
- **Leg 111 (Mt. Woe chests), open (2026-11-15).** f13800: the target hand's pulse a step apart (88 px, both lags);
  f14397-f14405: the target's name ("Gargoyle") a frame later in the port; f14406+: 34 px under the window's bottom
  line at (136-147, 32-36).
- **Leg 115 (Dalton), open (2026-11-15).** The overworld sequence of the Blackbird (loc 1F4, f9900-f10230): a vertical
  beam (x 125-131, f9960-f10050, 142-1308 px), whole frames (f10080-f10110, f10230) and the Blackbird itself, drawn by
  the cartridge on f10170-f10200 at (72-183, 95-182) with no OAM on screen (a background layer) and absent in the port.
  Not read.
- **Leg 110 f26100 (10480 px at both lags), open.** Mt. Woe's mist layer at another phase (as Death Peak's snow, 134).
- **Leg 74, the fight's boot: FIXED (2026-11-15).** The boot's pictures (f590-f643) keep the field's OAM, the draw
  list's order (battle_sprite_zorder.md, "The boot"); the port's are 0 px now. Still open: f2700 / f3000 (Ayla's pose).
- **Leg 29 f1659-f1660: FIXED (2026-11-15).** Lucca's fall two pictures late: the close's C1/41BE / C1/416A publish
  the fallen pose two rows before the HP write (battle_pc_pose_ladder.md sec. 8). Still open in the leg's fight: three
  windows of alternate frames (f1206-f1219, f3182-f3190, f3734-f3749; 294-676 px), not yet read.
- **Leg 29's fight is the cartridge's frame for frame (2026-11-15).** Fixed after the fall: the enemy's hop in place
  (a script's op C4 / C5: a picture early, three hops) and the close of Marle's actions (the baked crossbow pose at seat
  1's anchor, f2116-f2119 and three single pictures). f790-f6696, every frame at the fight's lag: 0 px. The last three
  (f6697-f6699, 25 px) are the exit's frame (timing).
- **Leg 47 never won the race; the win softlocked the port (2026-11-15, GitHub issue 10).** The route crosses the race
  with no input, so the player's finish ($7E:4788) and the three tasks it leaves ($4677, $4755, $416D) were never played:
  the port had none of them and its stage had no END. Ported, and played by the BRANCH leg `47b_race_win` (from
  46_johnny's state: Up off Johnny's lane, one boost before the line): SAME, the run-out's pictures 0 px, loc 0E1 on the
  cartridge's frame. The scene in 0E1 after it is a frame early in the port (control back f4573 / f4574); 0DF's after
  the lost race is two late (f3243 / f3241): the location's load clock (timing). sequence_table.md sec. 12, "The WIN".
  On the cartridge's clock (`cmp 47b_race_win --clock`, 2026-12-25) it is the one route leg whose tape is still lost, at store
  25072 of 72668: the cartridge's $2141 is 4A and the port's 33. It is the harness, not the game. Both are the race engine's
  pitch (command 89, a store a frame outside any JSL: $7E:4BD7 / 4BDC). On its own clock the port sends the cartridge's 2371
  pitches, value for value (what differs is one `81` stop sent twice in its poll, store 46584, the counted poll's class). On
  the tape, the sound posted just before (`19 98 80 00`, $7E:3795, cartridge f2859) comes 17,089 APU cycles early, one frame:
  its JSL waits for the tape's cycle, and the engine's next pitches come a frame late (33 twice). The leg is SAME both ways.
  That frame is the SPC clock's, not the race's order: on the port's own clock each of the leg's 96 commands falls between the
  same two pitches as on the cartridge.
  **What this says about the route:** it is ONE way through the game. Where the game branches on what the player does
  (a minigame won or lost, a choice in a box, an optional fight) only the branch the route took is exercised. Branch
  legs are the tool for the others; none but 47b exists yet.
- **Leg 95, Magus's fire (f17340-f17406): fixed 2026-11-15.** The bursts were not added over the hall (up to 11171 px,
  34 pictures): the effect's window masks compared raw where no window is on. 0 px now. battle_effect_orbit.md.
- **Open: the re-race with the Race Log (`FF 09`) is not played on either side (2026-11-16).** Scene 223 / 225: Johnny's
  talk opens with `C9 DD 12` (event op C9, C0/3780: no item $DD -> jump), so the robot's mode choice -- the only writer
  of `$7F0136` bit 7, which the bike's `16 36 80 86 05` turns into `FF 09` -- needs the Race Log, and no state of the
  route holds it (the chest on Lab 32's road is not opened by legs 48 or 107). A branch leg that takes it, picks the
  mode and races is what would grade `FF 09`'s setup (the six patched bytes) and $7E:4677's lanes at 46C3.
- **Leg 48 (Lab 32's road), the Octopods a picture early: FIXED (2026-11-16).** The audit's f5100 sample (25 px, an eye)
  was the visible end of a general bug: every animation step of a class-1 field sprite was drawn in the frame of its
  `$0F01,X` commit, one drain visit before its tiles and template (861-918 px on three pictures in five while the three
  walk). f5040-f5160, every frame: 0 px. anim_drain_cad9.md sec. 17.
- **Leg 08 (Leene's Bell), Marle's snap to the stall's tile: FIXED (2026-11-16).** The audit's f1200 sample (110 px). Op
  0x96 on its target's tile runs the centre snap C0/305D each visit, which publishes 10 / 10, then 00 / 10, and the
  selector C0/5614 on it: 10 + 10 = $20 is the RUN for a character below 4, so Marle runs eight frames (`$1686` 06 by
  C0:5684 on f1185) and walks again on f1193. The port's snap published nothing and re-selected nothing: `$1906` /
  `$1986` stale, the walk's frames through the snap (105-237 px on fifteen pictures). f1150-f1260, every frame: 0 px.
  ct_vm.c mvArriveSnap305D; checks field-picture-tile-snap-reselects-the-animation, leg-window-tile-snap-anim.
- **The audit's grid, 2026-11-16 (build with the race's win).** A picture every 300 frames over the 76 legs that had a
  differing sample: 2,900 samples, 539 differing at both of the usual lags -- stretches a frame or more off for a timing
  reason counted in. The windowed pass (best lag in -2..+5) is what separates them; legs 08-34 read so far have one
  sample each that fits no lag (11 f3300 6 px, 12 f2100 14 px, 17 f1800 98 px, 21 f1500 10 px, 32 f7500 48 px, 34 f16800
  148 px): open.
- **Legs 32 and 21, a sprite's priority is its template's: FIXED (2026-11-16).** The audit's leg 32 f7500 (48 px) and leg
  21 f1500 (10 px) samples. The pieces' OAM attributes are written with the template; the port read `$0C00,X` /
  `$0C01,X` live. 32: f7470-f7530 0 px; 21: f1480-f1520 0 px. anim_drain_cad9.md sec. 18. Still open from that batch:
  the Gate's window edge (legs 11 f3300, 12 f2100: 3-31 px on three frames in eight while it opens), leg 17 f1799-f1800
  (98 px, two frames), leg 34 f16800 (148 px, a fight).
- **Leg 17 (the castle, loc 07A), the torches two frames ahead: the tile animation's phase (2026-11-16).** The audit's f1800
  sample (98 px on f1799-f1800: the flames and the glows under the floor). The room loads on f1541 on both sides; from
  there the runner's call counter `$051D` is one behind in the port (BC for the cartridge's BD on f1794) with `$0153`
  equal, so records 0-5 take the other parity and their accumulators (`$05B0`: 2448, 24F4, 25A0) step on f1794 / f1797 /
  f1801 for the cartridge's f1795 / f1799 / f1803. One call's difference at the load -- the class of legs 58 and 90
  (the load's own frames). Not proven here from one state; the count is what was measured.
- **Leg 34, the prison's fight: FIXED (2026-11-16).** The audit's f16800 sample (148 px) and four more things the fight
  showed once it was read frame by frame: a hidden enemy's palette at the staging (C0/05F4 `JSR C0/72B4`), its stored
  on-screen pixel and the drain's FF in the record, an enemy off the alive list still drawn, the script's hide a picture
  later, and op 5D (never ported: the called guard a picture late). f15480-f16840, every frame: 1361 of 1361 at 0 px.
  battle_entry.md, battle_asc_ops_orbit_shake_offsets.md sec. 9.
- **The draw gate (2026-11-16): an object is drawn from its first staged template.** Found through leg 34's hidden
  enemies (the host wrote its ticker's frame over the drain's `$0F01,X` = FF) and measured on leg 63's bridge (objects
  latched on f1543 are on the picture of f1546 / f1547, not f1545). field.c draws on `$1B00,X` bit 7 and writes nothing
  to `$0F01,X` under the legs. anim_drain_cad9.md sec. 19. Leg 63 itself: by f1543 the port's script
  runs two frames behind the cartridge (the latch above: f1545 for f1543), and the party stands 2-3 px further west
  and a walk frame apart (`$0F21` 08 for 09; HYPOTHESIS: the script stops the pad's walk two frames later): 734 px in the party's box on every picture of f1500-f2030 at every lag, 0 px
  from a state cut on f1530. Where the two frames come from was not traced (the room loads on f504; the load's own frames are the class of legs 58 and 90).
- **Legs 11 and 12, the Gate's ring: FIXED (2026-11-16).** The audit's f3300 / f2100 samples (3-31 px on three pictures in
  eight). The ring is BG3, and BG3's drift was a frame ahead since the song's upload on f1569: the port ran the camera
  leg again on the frame the upload returned. Leg 11 f3250-f3340: 91 of 91 at 0 px. song_load_freeze.md sec. 9. Leg 12
  f2070-f2130: 59 of 61; f2101 / f2102 keep 2 px each on row 51 (x 126-127, then 133-134): open. They are pixels of OAM #6 (tile 10C, a sparkle
  moving 7 px a frame) that the cartridge shows and the port does not. The room's five sparkles (objects 16-20, class 0)
  commit their frame 03 one after the other -- f2096, f2097 (two), f2098, f2101 (the drain is refused while the
  upload gate `$09A0` holds work, C0/CA76's prologue). Not the uploads' latency: C0/B1B2 sends the whole queue in the
  NMI that reaches it (B1D1 `LDA $A0,X / BEQ ->B201`, two DMAs an entry, B201 `STZ $A0`). Five sprites overlap on
  those pixels (OAM #6, #11, #19, #23, #27); which one the port draws differently is not read yet.
- **The audit's window pass, 2026-11-16 (build 515bf1f, before the song-load fix above).** The 76 legs that ever had a
  differing sample, a picture every 300 frames, each graded at the port frames -5..+2 around the cartridge's: 4786 samples,
  4187 equal at one of the two usual lags, 104 equal at another lag only (a stretch a frame or more off), 495 differing at
  every lag. Of those 495, 402 are in fifteen legs' long stretches (26: 61, 35: 37, 49: 17, 55: 12, 58: 15, 65: 33, 78: 13,
  92: 26, 95: 10, 120: 18, 122: 17, 125: 21, 127: 61, 130: 22, 134: 39) and 93 in 48 legs with one to seven each (11, 12,
  17, 29, 30, 37, 38, 40, 42, 44-47, 51, 54, 56, 60, 61, 64, 67, 68, 71, 74, 76, 82, 86, 88-91, 93, 94, 96, 100, 101,
  103-106, 111-113, 115, 121, 131, 133, 135, 136). A sample that fits no lag is not yet a drawing difference: leg 63's
  party (above) and leg 37's mover (f4180-f4211: an object 6-7 px a frame along y 141-149, a frame apart on the two
  sides) are state a stretch's offset left behind. Each is to be read: fixed, or tied to the frame its offset began.
  Read so far from this list: 11 and 12 (fixed, above), 17 (the tile runner's counter since the load), 34 (fixed), 63.
  Leg 68 f290-f312 (the overworld, lag -1): the two followers' walk frames are out of step with the cartridge's (78-230 px
  on every picture); not read further.
- **Leg 68, the overworld's followers: FIXED (2026-11-16).** Not the seed: the walk an event hands back began a frame late
  in the port (the lead's init did not fall into its input frame) and the followers' init copied a lead that had not
  stepped. f20-f320: 76 of 76 at 0 px. ow_party_followers.md sec. 7. Leg 76 f600 (192 px in the same box): FIXED the same day -- the exit's `$027C` = 3 is the lead's own store, so the
  followers stand on that frame (ow_party_followers.md sec. 8); f570-f611 0 px.
- **Legs 56 and 61 (2026-11-16, read by a triage subagent and confirmed).** 56 f300 / f600 / f900 (590-623 px): not the
  game -- the WRAM seed kept the sprite its own run of fn0 chose on a fresh cartridge's levels (loc 1D1's master, `83 E0`
  for the state's E1); the seed takes `$1101,X` now. 61 f2400 (62 px): a real one -- the fight's boot pictures are the
  field's OAM with the field's OBJ priority; battle_sprite_zorder.md. f2388-f2447 0 px.
- **Legs 51, 54 and 64 (2026-11-16, read by triage subagents; the fixes confirmed here).**
  - 51 f600 (5774 px, the fight from f585): FIXED -- the boot never stored `$CA25` = 08 (D1/F290), so a leftover request
    in `$CA24` installed HDMA preset 2A; f586-f623 0 px. FIXED the same day beside it: f624-f627 (300 px, the room's lights) and the
    hand-over picture f585 (304 px) -- the base palette page is copied onto the live one twice, by the field's staging
    (C0/0409, f584) and by the boot's stager after the song's upload (CC/E6EC, f622); the port made one copy, at the
    entry. battle_boot.md, "The palette pages at the entry". f584-f640, every frame: 0 px.
  - 54 f300 (1853 px): not the game -- the room's script-drawn tiles are in VRAM, which a WRAM seed does not carry (the
    class of leg 53's loc 0EB above); played from leg 53's start the same frames are 0 px. 54 f600: the load's own frames
    -- 0E6's load is 37 frames on the cartridge and 38 in the port (the ramp's first step f349 / f350), and with one idle
    frame put in the port's pad at f349 every picture of f340-f740 is 0 px.
  - 64 f600 / f900 / f1500 / f1800 (all in loc 08A): the load's own frames again, the other way -- the ramp's first step is
    f412 on the cartridge and f411 in the port, and every room-clock cell runs a frame ahead from there while the pad's do
    not; two parks of the main loop then leave the tile runner 3 runs behind and 35 ahead (it runs from the line-211 IRQ
    on the parity `$0153` was left with). From one cartridge state cut after the load every picture is 0 px (f583-f640,
    f725-f942, f1480-f1520, f1780-f1820). Seen there and not followed: `$1C2E` (object 23's `$1C00,X`) reads 03 on the
    cartridge and 07 in the port from an A press on f726; the script pointer's mirror `$11AE` is rewritten at the
    object's next visit after a song park (0940 for the cartridge's 0942, eight frames).
- **Legs 26, 127 and 134 (2026-11-16, the second triage round; three subagents, read-only).** What they classified is
  theirs (cut-state runs, not re-measured here) unless marked CONFIRMED; the fixes were derived and measured here.
  - 26 (61 samples): two chains, each 0 px from one cartridge state. (a) f5100-f6300, a Hench one pixel lower: fight
    1's exit is released a frame apart (`$0117` 01 -> 00 on f4688 for the port's f4687; the 2026-11-07 class), so the
    pair's scripted walk starts a frame earlier and ends on the same frame -- one step more (`$189C` 28C3 for 28BC);
    from a state cut on f4760 every cell and the picture at f5110 are equal. (b) f7800-f24300, loc 0C6 a line off and
    the Yakra fight after it: the room's load is 77 frames on the cartridge and 78 in the port (the load clock), the
    pan's first step f7414 / f7415 and its stop on the same frame -- one step short (`$1D0E` 0B for 0A); from a state cut
    on f7380, 16 samples f7500-f24300 are 0 px. FIXED on the way (CONFIRMED, real ones): the door before that room
    opened a picture early (568 px, f7248) -- the block is the IRQ's to write, on its parity
    (field_doors_occluders_decisionbox.md sec. 4; a chest's lid the same, leg 93 f26048) -- and the lead's outline was
    behind the door frame on f7272-f7275 (23 px: his pieces keep their template's priority).
  - 127 (61 samples): the start is the mid-walk cut (played from leg 126 the first 407 frames are 0 px). From f753 a
    time shift whose first cause is found but NOT one of the closed classes: the song upload of op `EA 29` parks the
    main loop 41 frames on the cartridge (f714-f754) and 40 in the port -- `$0153` on the other phase from there, the
    fight's call a frame late (`$0117` = 21 on f894 / f895), the ATB a tick behind, another fight by f12300. FIXED
    inside the park: the clouds stood a line on for its 38 pictures (4013 px) -- the screen's layer scroll is the last
    table build's (song_load_freeze.md sec. 10). OPEN: why
    the upload is a frame short (and whether outside the chained run too). FIXED (CONFIRMED): the Golem Boss in full
    colour on three pictures before its fade from black (f412-f414, 1676 px) -- a zeroed palette row is black.
  - 134 (39 samples; f300, f4800, f12300, f12600 read): loc 0F4's load from the overworld is 35 frames for the
    cartridge's 36, all three times (f64 / f65, f12342, f13552); every other load of the first 15,100 frames is equal.
    The play clock is +1, +2, +3 from them, C0/0C70 seeds `$01F8` one on (06 / 07 at 0F2), and the idle animation's
    roll (C0/A22A `INC $F8 / LDA $FE00,X / CMP #08`) falls on another object (f4770: object 7 on the cartridge, 6 in
    the port). From states cut after each load the samples are 0 px. Not derived: why 0F4's load alone is short.
    Seen and not read: one picture at 0F4's exit (f382, 19,712 px: the old room very dim on the lower lines on the
    cartridge, black in the port).
- **Legs 35, 65 and 92 (2026-11-16/17, the third triage round; three subagents, read-only).** Classified by them from
  cut-state or shifted-pad runs (not re-measured here) unless marked.
  - 65: FIXED (CONFIRMED) -- the battle target hand drawn opaque where the cartridge half-adds it under the mist (131-138
    px, f32988-f33005 and f37621-f37638; check field-picture-target-hand-under-the-mist). FIXED 2026-11-19 (the step around CD/0453: none on its entry frame, two on its return's; checks field-picture-teardown-*): the description
    box's typewriter a character off for 10-20 frames at a time (f43170: the port steps on the frame `$A013` clears, the
    cartridge does not -- C1/007E's wait CD/04A6 types nothing; f43191 / f37973: the cartridge steps twice, a direct
    CD/3E75 on top of CD/04AA's step; battle_message_window.md sec. 6). OPEN, real: f37958, one picture -- after an enemy's
    action the cartridge restores BG3's tilemap / scroll on one frame and TM / TS / the colour math on the next; the port
    does both at once (30039 px). f37800 and f40500: 0 px from cut states.
  - 35: the Dragon Tank fight's boot is a frame short in the port (`$1E01` = 08 on f1724 for f1725, the band's seed f1725
    for f1726: 14 frames from `$7C` = 0 against 15); with one idle frame taken out of the port's pad at f1780 every
    sample f1800-f21600 is 0 px except the screen shakes, whose `$C0:FE00` reads run off `$7C` a frame apart. OPEN,
    picture: the tank's hull colours during the boot (631 px, f1709-f1727), one HUD-window colour step on f1740, a spark
    tile on the wreck (f21789-f21792 / f21809-f21812, 24 px), the wreck's debris four frames longer (f22532-f22535).
  - 92: timing -- loc 0A6's load is 45 frames for the cartridge's 44 (ramp f1296 / f1295); the play clock, `$051D` and
    `$01F8` stay a step behind and the torches flame a step apart. 0 px from states cut on f4000 and f26320.

## The overworld's unported natives and maps (2026-11-18: legs 44, 86, 115)

Port bugs, fixed (disasm/notes/ow_objvm.md "The natives of 2026-11-18", ow_colour_math_per_world.md's last section):

- **Leg 44** (the Day of Lavos, 1F7): f2382-f2511 the record's green grid (BG3 on the sub screen added to BG1 / BG2: the
  compositor's sub-screen math reached BG3's pixels only), f2445-f2460 / f2477-f2480 / f2697-f2700 the static (C2/7A56,
  7AAF, 7ADA, 7AEB unported; no BG1HOFS channel read; C2/09C5's extent), f3900 the rain (C2/7A0C / 7A31 unported). Every
  world frame f2370-f2760 and the samples to f4300 are 0 px at port -1.
- **Leg 86** (the Magic Cave opens, 1F1): f14947-f15146 the beam (C6/E000 and C2/7911 unported). The world stretch
  f14909-f15170 is 0 px at port -1.
- **Leg 115** (the Blackbird over 1F4): f10172-f10226 the ship (in the world's own BG1 map packet; the port loaded a
  capture taken with it removed) and the fixed colour's ramp (C6/E170 / E1FF / E237 unported). 0 px at port -3.

Timing left in leg 115 (TRACED 2026-11-19, the battle exit's class, closed 2026-11-07): the Golem fight's exit releases on
another frame -- the ack cells `$0117` / `$0118` part on f8493-f8498 and `$0153`'s parity is opposite from there on; the
room's objects run a frame out of phase (object 0's two-op loop, object 11's cadence), object 8's script posts `88 80` on
f9731 for the cartridge's f9733 and asks for the exit on f9829 for f9831. The port's world runs three frames ahead of the cartridge's --
on the first world frame f9888 the scripts' waits read 35 in the port for the cartridge's 38 (block $0DB0 +0A), and at
f9872-f9884 the port already holds the world's objects while the cartridge is still loading -- and every world picture
to the leg's next load fits port -3 (f10100: port f10097 0 px; the flashes of f10128-f10208: port f10205 / f10206 for
f10208).

Still open in these scenes, WRAM / VRAM only (no measured picture): the hidden tilemap columns during a scroll (leg 44
f1000-f1600: 30-100 words, the staging ring's leftovers in a row's whole-slot DMA); C2/2C93's rebuild after the time
gauge / world map (no VRAM clear before it).

## The gate warp a frame late (2026-11-18: legs 62, 72, 73, 85, 107, 105, 37)

A port bug, fixed: the native warp's program opened on the frame after the jump's (C0/3FD3 runs the quiesce, the JML and
FD/DB97's setup in the frame whose head finds `$19` at 0). Every scene after a gate ran a frame late against a pad that
did not: legs 62, 72, 85 and 107 were DIFFERENT for it and are SAME now (their rows above called them timing: the first
cause was this), leg 73's end picture went from 14407 px to 0 (still DIFFERENT on a chain). 104 of 138 legs SAME.
Exposed by it: loc 008's reboot load after the gate return is one frame short in the port (the NMI-off load clock).

## Leg 84's end picture (2026-11-19)

281 px, static: Crono's idle look (anim 21, C0/A1E9-A249) on the cartridge, Lucca's in the port. The roll is one of
three a 128-frame beat (`$0158` & 7F = 7F; `INC $F8`, `$FE00[$F8]` < 08) and the port's `$01F8` is two draws behind
(36 for 38 on f8355) with `$0158` three frames behind: loc 029's scene takes control on f6903 for the cartridge's
f6900 (both sides loaded 029 on f3846; the cadence after that load) and 028 loads on f7336 for f7333. Timing (the load
clock), not a draw bug. Found on the way and FIXED: the world's entry zeroed the whole object page (C2/0471 zeroes
the class words alone) -- `$1608` / `$160A` differed from f1210 to the leg's end.

## The legs' sound commands, command for command (2026-11-20)

`tools/leg_sound_cmp.py` (and, across the route, a scratch sweep of the same comparison): each leg's sound commands -- the
command byte and its first parameter, in order -- the port's against the cartridge's. A difference here is not timing:
it is another sound, a missing one or another order. Found and fixed that way (audio_commands.md): the Equip list's
second blip, a fight's script sounds after the menu pass, the naming screen's first post, the world's main loop inside an
upload, no script after op 0xFF < $90. Of the first 97 legs, 84 now send the cartridge's commands exactly.

Open, each the leg's FIRST difference (later ones follow from it):

| leg | first difference | what is known |
|---|---|---|
| 24, 25 | a menu blip `19 00` four frames before the cartridge's, beside the second PC's ready chime `19 42` (leg 24: cartridge chimes f5070 / f5074, blip f5076; port on the cartridge's clock f5071 / f5075, blip f5073) | the fight is in step until there; the pad's press reaches the battle menu four frames early -- the menu pass's input, not sound |
| 35, 63, 65, 94 | a `19 42` / `19 00` / `18 xx` two or three frames apart in the other order | the same family (which frame a pass or a chime falls on) |
| 43, 51, 99 | fights that part earlier in the leg | not looked at command by command |
| 54, 55 | one extra `18 xx` in a run of them, three frames after a regular one (leg 55, End of Time, obj24's function at $0C2A: cartridge f206, 218, 224, 230, 236, 244, 250; port 205, 217, 220, 226, ...) | a function called again as soon as its `00` has run; the port's object got a visit one tick after its E8 where the first time it waited four -- the call / return scheduling |
| 85 | extra `18 6E` | after the leg has already parted |
| 47 | -- | the tool's: the race stage posts from its own code, not from the two command PCs |

Leg 55's extra `18 A7`, measured further (obj24 of the End of Time: `$11B0` its script pointer, `$1C30` its priority,
`$1031` its countdown, both sides per frame). The steady cycle is the same on both: called (`$11B0` = 10CA, countdown
0), the E8 on the next frame (countdown 4), three frames of countdown, the `00`, called again -- six frames. They part
once, at the start: the cartridge's object is CALLED on f212 and its E8 only runs on f217 -- for f213-f216 nothing of
it moves, the countdown standing at 0, right after its own `E5` (the tile copy at $0C31, f201-f204) -- with the
countdown reloaded to 4; the port's call lands on f217, the E8 runs in that same frame with the countdown left at 0,
the `00` on f218 and the next call on f219: one cycle of three frames, one sound more. So it is the frames the main
loop spends on the E5's transfer (no event pass in them, `$0117` bit 5) against the caller's op -- which of them comes
first -- not the sound. Not fixed.

**Fixed 2026-11-20 (legs 54, 55).** It was the touch latch, not the scheduling: `$01EB` is written only by C0/881E's
head (`LDA #80 / STA $01EB`) and by the scan; while the camera aligns for the `E5`'s copy (`$0138` = 1 / 2, C0/1781's loop
runs C0/885A, not C0/881E) the hit of f202 stands, and on f212 -- `$0138` cleared by C0/88D8 -- the lead's op 0xB0 calls
the touch with it. The port's latch was one-shot. Check: `leg-window-touch-latch-stands-through-the-camera-align-vs-
cartridge`.

## The cartridge's clock, redone (2026-11-20)

`cmp --clock` now charges the CPU nothing for its own code (the tape holds it) and real time only for polls of the SPC's
ports; every store waits for the tape's cycle (leg 20: 293,093 of 293,093 stores, none late). The earlier mode priced C7
itself and was late by its own error, which moved the fade's lattice: most of what it reported was the harness's (the
menu blip beside a ready chime on legs 24 / 25 / 35 / 42 / 63 -- leg 24's fight is the cartridge's frame for frame in
plain mode). On the tape legs 20, 24, 25 and 33 -- DIFFERENT in plain mode -- are SAME: with the SPC fed at the
cartridge's cycles the port plays them as the cartridge does, so what plain mode shows there is the SPC lattice's timing
class and nothing else. Real differences the tape found: a song command's record left in the mailbox for a load's queued
JSLs (leg 29), $7E:317E's 8-bit STZ (leg 47), the ATB handler's whole run while a PC's turn is pending (leg 51: an
enemy's turn 8 frames late), the touch latch (legs 54 / 55), a $C3 stage's driver reset sixteen frames early (leg 47).

## The route's end: legs 138-160 (2026-11-27)

The route now runs from power-on to "The End" in one chain: 23 legs from leg 137's summit -- the End of Time, the Last
Village's shop, the Black Omen's 135 / 136 circuit for levels (eleven legs of fights, six of restocking), the bucket,
the nine fights of the shell as one battle chain (leg 157, 160,000 frames: no field moment between them), the form past
the shell and the Shelter (158), the inner form, the Lavos Core and the fall to the fair (159: 1DF's entry gives no
place to cut -- a state there has no lead yet and does not seed the port), the fair, the farewells and the credits (160).
The party is Marle / Magus / Ayla at level 54; the Core fell to Haste, Ayla's Triple Kick on the left bit and Magus's
DarkMatter while it is down (found by a backtracking search over the cartridge's own states: 147 turns, 8 steps back).

On the cartridge's clock all 23 are SAME, each end picture 0 px. On the port's own clock twelve are SAME and eleven
DIFFERENT (139, 141, 145, 146, 150, 151, 153, 154, 157, 158, 159): legs of fight after fight, where the SPC's lattice
moves a fight's exit a frame or two, the play clock with it, and `$29AD` -- the next fight's RNG cursor (C1/800A) --
with the clock: other rolls, another fight (the 2026-11-07 class; the tape puts the cartridge's clock back and the
legs are the cartridge's). What they found on the way, all fixed:

* **Leg 138 -- the maxHP clamp is every combatant's.** C1/EC7F walks all eleven at each action's close and brings a
  curHP above its maximum down (ECD1), staged delta or not. Incognito's op 07 turns into the hidden Peeping Doom, which
  takes the actor's 110 HP over its own maximum of 1; the port clamped only a combatant it had a delta for.
* **Legs 150, 154, 156 -- the fight loop's counter after a world map.** `$0027` (C1/8121 `INC`, handlers on odd counts,
  C1/82A2) is the high byte of the world program's BG1 vertical scroll (C2/09E2 `STA $26,X`): the fight's first handler
  pass falls on the parity the world map left. The port stored the scroll cells a frame after the rebuild that reads
  them, so `$26` was 0000 and every fight after a world map ran a pass -- two frames -- early. With a long practice fight
  (Spekkio's, lost on purpose for his heal) a party member's turn came ready inside those two frames and the pad's
  command went to another turn. This counter is the likeliest cause of other fights' two-frame leads in this ledger.
* **The pictures of the end's fight** (the private route's audit, then pinned on legs 157 / 159): an enemy sheet of
  more than 0x200 tiles (the Core's face), the shadow's attribute a frame early, the tilemap's cells past the staged view
  under a line wave, a sub screen with one BG layer more (the speed lines), the windows on the one arena layer the main
  screen carries (the revive's discs), one of two arena layers behind a window (the collapse), and OBJ priority 0
  behind BG3's priority tiles.

Open on the end's fight (the private route's audit of the Core's leg, 376 of 388 pictures at 0 px before the last four
fixes): the cross-fade to the square after the collapse (TM 11 TS 02 CGADSUB 01 with window 1 on BG1: the scenery's
priority tiles take another mix, 7120 px on one sample), two samples where the vortex is a frame apart from the sprites
(416 / 3631 px at port +0), and four samples of a menu list three frames apart (858-1005 px).

## Side quests: the first branch, into Ozzie's Fort (2026-12-12)

`137b_ozzies_fort`, a branch of leg 137 (Crono back from the summit, the End of Time, story D5, Ayla / Magus / Marle):

| stretch | what the pad does | cartridge = port |
|---|---|---|
| f0-f2925 | leg 138's own opening: Spekkio's room 1D1 (the heal), back to 1D0, the pillar to the Epoch 1D9 | 1D1@110, 1D0@2379, 1D9@2926 |
| f2926-f5334 | A at the Epoch (1F7@3511, back to 1D9@3548: the time gauge), Down four times -- "600 AD / Middle Ages" (leg 138 goes five, to 12000 B.C.) --, A, Marle's "Let's go!", A | 1F1@5335 |
| f5335-f6152 | the flight from (624,600) to (984,432) at 2 px a frame, four frames up, A: the landing at (984,424) (`$027E` 02 -> 00); eight px left, up onto the entrance's cell -- the banner "Ozzie's Fort" --, A | 0B1@6153 |
| f6153-end | the fort's hall: "OZZIE: Come on in! This's the Great Ozzie's place." and the rest of his welcome by its boxes, until the player has control | control back @7435 |

Verdict: **SAME** on the port's own clock and on the cartridge's -- every chain on the same frames, the end picture 0 px.

How the entrance was found (for the next ones): the world's entrance records are at `$7E:7E00`, seven bytes each, `$1B38`
of them (world.c CtWorldLoadTriggers): byte 0 = the cell's x in 16-px cells, bit 7 apart (a second record of the same
place has it set: Hero's Grave / Northern Ruins, the Magic Cave); byte 1 = y in 16-px cells; byte 2 = the name's index in
the table at C6/F400 (the banner's, C2/6263); bytes 3-4 = the destination (& 1FF) and arrival flags; 5-6 the arrival
tile. 600 A.D.'s list, decoded from the state: Ozzie's Fort 0B1 at (61,25), Fiona's Villa 09E at (25,42), the Sunken
Desert 09F at (22,44-45), the Giant's Claw 0C3 at (59,37), the Sun Keep 0BF at (78,9), Hero's Grave / Northern Ruins 041
at (77,43), the Denadoro Mts 091, the Cursed Woods 08C at (15,47). A world entrance takes an A press on its cell; the
Epoch lands on A only where the ground lets it (at (984,432) it did not, four pixels up it did -- not derived).

### The fort's first two fights (2026-12-12)

Two more legs, each a branch of the one before it (a branch may name a branch: `prev_of` takes the named leg's end state).

`137c_ozzies_fort_flea_plus` (5440 frames, from 137b's end):

| stretch | what the pad does | cartridge = port |
|---|---|---|
| f0-f459 | Up the hall's carpet and stairs | 0B7@208, control taken @340 |
| f460-f1959 | the scene in 0B7 by its boxes (A every 60 frames), the fight opens | -- |
| f1960-f4959 | the fight with Flea Plus: A every 12 frames (the first command of whoever's menu is up: attacks only) | 2000 G @4858 |
| f4960-end | the boxes after it | control back @5387 |

`137d_ozzies_fort_super_slash` (6760 frames, from 137c's end):

| stretch | what the pad does | cartridge = port |
|---|---|---|
| f0-f359 | Up through 0B7's door | 0B2@159 |
| f360-f3159 | Up between the guillotines: Ozzie's scene by its boxes | control taken @379, back @3090 |
| f3160-f4659 | Up into 0B8, the scene before the fight by its boxes | 0B8@3247, control taken @3383 |
| f4660-end | the fight with Super Slash, A every 12 frames | 2000 G @6257, control back @6721 |

Verdict: both **SAME** on the port's own clock and on the cartridge's, every chain on the same frames; end pictures 0 px
(137c's at port -2, 137d's at +0). Both fights are whole boss fights the route never had (their enemies' scripts, counters
and the rolls of some 3000 and 1600 frames of battle), played by the port from the cartridge's state.

What the pads do not do: a tech, an item, a target choice.

### 0B3 and the door to the last room (2026-12-12)

`137e_ozzies_fort_traps` (2192 frames, from 137d's end). 0B3 and 0B4 are one map of several rooms (`$7E:30C0` /
`$7E:7040` printed from the state); the walk is `playthrough.py goto`'s (a BFS over those planes).

| stretch | what the pad does | cartridge = port |
|---|---|---|
| f0-f559 | Up through 0B8's door; 0B3's entry scene by its boxes | 0B3@159, control taken @292, back @548 |
| f560-f1989 | from tile (2,40) right and up towards the corridor at (11,31): Ozzie's scene on the way, by its boxes | control taken @778, back @1984 |
| f1990-end | Up through the corridor's door; 0B4 and the first frames of its scene | 0B4@2060, control taken @2103 |

Verdict: **SAME** on both clocks, every chain on the same frames, the end picture 0 px at port -2.

The pad takes neither chest of 0B3 (the one by the blade is not opened), and it does not use the room's other exits.

### The last fight is not in a leg: this party lost it three times (2026-12-12)

0B4's scene (A every 60 frames from 137e's end) opens the fight on the eleventh press: Great Ozzie (id A8, 6000 HP),
and ids A5 and A0 (4000 HP each). The party arrives as the two fights left it (396/610, 568/678, 739/762; MP 80/85/74;
no Tonic in the bag). Played on the cartridge by `tools/battle_pilot.py` from that state:

| try | the pilot's options | how it ended |
|---|---|---|
| 1 | attacks on A5, heals by seat 0's tech row 3 under 50% | the party fell at about +9800 frames; A5 at 261, the others untouched |
| 2 | seat 1's first tech (8 MP, it hit all three for about 660 each) instead of its attack | the party fell at about +4000; 4671 / 1356 / 2677 left |
| 3 | as 2, with seat 0 casting row 5 | the same frames as 2: seat 0's window did not open before +2549 |

Measured by hand from the fight's first frames (two commands, then idle, the state read every 150 frames): the gauges
(`$AFAB`) stand still for some 600 frames at a time while `$95D5` reads FF, and each PC loses about 150 HP in such a
stretch. With one command a PC every 1100 frames or more, the party does not outlast 14,000 HP of enemies. Nothing here
compares the port: no leg holds the fight. A way through it (another party, levels, a counter the scripts leave open) is
not derived.

### The fort from end to end with the route's last party (2026-12-13)

Five branch legs off leg 155, the party of the route's end (Marle, Crono, Ayla; levels 54 / 50 / 54; 99 Full Tonics):

| leg | frames | what it plays | cartridge = port |
|---|---|---|---|
| `155b_strong_party_to_ozzies_fort` | 47904 | leg 156's own first 43760 frames (out of the Omen, Spekkio's heal, the Last Village's shop, the Epoch back at 1D9); then "Full speed ahead!" (156 disembarks), the gauge four eras down, the flight, the landing, the entrance, Ozzie's welcome | 23 locations in order, 0B1 last |
| `155c_fort_flea_plus` | 4216 | the hall, 0B7, Flea Plus by attacks alone | 2000 G, control back |
| `155d_fort_super_slash` | 6820 | 0B2's guillotines, 0B8, Super Slash by attacks alone | 2000 G, control back @6805 |
| `155e_fort_traps` | 2192 | 0B3 to 0B4's door (137e's pad: the same frames, 0B3@159, 0B4@2060) | control taken @2103 |
| `155f_fort_last_stand` | 23780 | 0B4's scene (eleven boxes), the fight with Great Ozzie, Super Slash and Flea Plus, the boxes after | 3000 G @23050, control back @23743 |

Verdict: the five **SAME**, every chain on the same frames, end pictures 0 px, on the port's own clock and on the cartridge's.

The last fight was played on the cartridge by `tools/battle_pilot.py` in two runs joined (`PILOT_TARGETS=a5,a0,a8`, then
`a8`; `PILOT_TECH=1 PILOT_TECHROW=1:7`): seat 2 (Ayla) attacks, seat 1 (Crono) takes row 7 of his list at 2 MP a turn
(the MP byte falls by 2 a turn, and seat 0's by 1: a combined tech; which one was not read off the screen). A5 falls
first, then A0, then Great Ozzie from 6000; the party's HP never falls under 800. Some 22,000 frames of one battle with
three scripted enemies, their counters and combined techniques, played by the port to the same frame.

A leg cannot start inside a battle: `cmp` seeds the port as a field scene (`--scene <loc> --loadwram`). A first cut of
155f that began on the fight's first frames compared as DIFFERENT with a scrambled port picture -- the harness's limit,
not a finding about the port. 155e therefore ends on the field at 0B4's door.

### The fort's end: 0B5 (2026-12-13)

`155g_fort_ozzies_end` (8345 frames, from 155f's end):

| stretch | what the pad does | cartridge = port |
|---|---|---|
| f0-f1227 | 0B4's upper door (tile (41,3)), up 0B5, the scene by its boxes: a fight opens | 0B5@207, control taken @446 |
| f1228-f5227 | the fight: two enemies, id A7 and id F1 (10,000 HP). Plain A presses drew the box "What are you aiming at, you fool?"; the pilot's attacks on F1 (`PILOT_TARGETS=f1`) end the battle at once | -- |
| f5228-f6007 | the boxes after: the party is back in 0B4 | 0B4@5718, control back @5978 |
| f6008-end | up through the door again, 0B5, its last scene by its boxes | 0B5@6170, control taken @6421, back @8338 |

Verdict: **SAME** on both clocks, every chain on the same frames, the end picture 0 px.

What F1 and A7 are, and what the last scene shows, are not read from the scripts here: the leg is the cartridge's play
and the port's equal play, nothing more. The storyline byte stays D5 through the whole fort; which flag marks the quest
done was not looked for.

Not played: 0B3's and 0B4's chests, and every other side quest.

## Side quests: the Black Omen to Queen Zeal (2026-12-25)

Eight branch legs off leg 155, the route's last party (Marle, Magus, Ayla), one after the other; the fights played on the
cartridge by `tools/battle_pilot.py`. 288,353 frames. No state is a capture: each leg starts from the end of the one before.

| leg | frames | what it plays | cartridge's clock | port's own clock |
|---|---|---|---|---|
| `155h_omen_to_zeal` | 35864 | up from 135 by 136, 137, 138, 061 and 062 to 063 | SAME, 0 px | DIFFERENT: the party falls at f28314 |
| `155i_omen_063_up` | 1092 | 063, 064, 063, out to 139 | SAME, 0 px | SAME, 0 px |
| `155j_omen_halls_a` | 55902 | 139 to 13F and the fights between | SAME, 0 px | DIFFERENT: 13B at f31190, not f10260, then 1C1 |
| `155k_omen_halls_b` | 40701 | 13F, 13C, 140, 141, 142 to the hall 143 | SAME, 0 px | SAME, 0 px |
| `155l_omen_143_fight` | 12452 | the fight of 143, 061, 062, to 063 | SAME, 0 px | SAME, 0 px |
| `155m_omen_144_145` | 69470 | 065, 063, 144, the fight of 145 | SAME, 0 px | DIFFERENT: 145 at f63864, not f48320 |
| `155n_omen_146_060` | 19174 | 146, the fight of 060, 1C2, to 1C3 | SAME, 0 px | DIFFERENT: the end picture, 389 px |
| `155o_omen_queen_zeal` | 53698 | Queen Zeal in 1C3, 1A6 and 06B, the scenes after (1F6, 1D3, 15B), the hand-back on 1D3 | SAME, 0 px | SAME, 0 px |

The four that differ on the port's own clock are timing, shown three ways:

- **The cartridge's clock.** The same port, pad and start, fed the cartridge's sound stores and load ends, plays all four SAME.
- **The same events a frame or two away** (`tools/playthrough_align.py`: the pad moved with the port's event where the event is
  the cartridge's, a few frames off). With these moves every graded chain agrees to the leg's end, and the story, items, stats,
  party, gold, location and tile there are the cartridge's (`SYNC-ONLY`, end regions same):

  | leg | moves (cartridge frame, frames) |
  |---|---|
  | 155h | f3750 -1, f8165 +1, f33859 -1, f34944 -1 |
  | 155j | f4727 -2, f10015 +1, f34963 -1, f39751 +1, f49608 -2 |
  | 155m | f19824 +1, f37167 -1 |
  | 155n | f13167 +1, f14799 -1, f18745 -1 |

  Unmoved, 155h, 155j and 155m go another way: the keys fall out of step with the menus and the rolls change.
- **155n's picture.** Its chains hold the same values; what differs is the light of the two capsules and the two green lamps of 1C3.
  No single delay from -40 to +60 brings it to 0 px, because the room's animations do not share one delay: against the
  cartridge's last frame the play clock `$0400` and the counter `$051D` are equal at port -3, and the palette blocks' counters
  `$0530` / `$053C` / `$0548` / `$0554` at port -1. From one state on both sides (155n's end, 10, 17, 30, 40, 60 and 100 idle
  frames) the picture is 0 px each time: the room is drawn right, and only the phases differ.

A trap met here: 155h begins with a direction held, and a run of the port must be given the pad of the frame before the leg
(`last_key`), as `cmp` does. Without it the port is a frame off from the start and shows differences that are not there.
`playthrough_align.py` and `playthrough_triage.py` did not pass it; they do now.

Measured on main 9c5a4303 with the fight fixes of [battle_action_clock_stall.md](battle_action_clock_stall.md) and
[battle_end_ui_teardown.md](battle_end_ui_teardown.md) sec. 10. One process at low priority on the shared PC: 58 minutes on the
cartridge's clock and 17 on the port's own, run second.

## The verdicts on legs that begin with a button held, graded again (2026-12-25)

`playthrough_align.py` and `playthrough_triage.py` did not give the port the pad of the frame before the leg
(`playthrough.py`, `last_key`), so on a leg that begins right after a frame with a button held the port could start a frame
off. 35 of the route's 223 legs begin so: 53, 54, 87, 101, 102, 110, 112, 115, 124, 127, 136, 139-158, 101b, 155b, 155g, 155h.
Eight of them had a verdict of one of the two tools in the rows above, and all eight were graded again with the fixed tools,
then once more with the pad left out, on the same build (main 9c5a4303 with the fight fixes):

| leg | triage | aligned, fixed tool | aligned, pad left out | in the row above |
|---|---|---|---|---|
| 54 | GAMEPLAY-SAME | 0 warps | 0 warps | DIFFERENT; 3 warps |
| 87 | GAMEPLAY-SAME | 0 warps | 0 warps | GAMEPLAY-SAME |
| 101 | GAMEPLAY-SAME | 1 [f7174-1] | 3 [f222+1 f2575+1 f7174-1] | GAMEPLAY-SAME |
| 102 | GAMEPLAY-SAME | 1 [f120952-1] | 1, the same | DIFFERENT before its fixes; 3 warps |
| 115 | GAMEPLAY-SAME | 0 warps | 0 warps | GAMEPLAY-SAME |
| 124 | GAMEPLAY-SAME | 1 [f27003-1] | 1, the same | GAMEPLAY-SAME |
| 127 | GAMEPLAY-SAME | 3 [f21021+1 f21658-1 f32041+1] | 12 | GAMEPLAY-DIFFERENT; 6 warps |
| 136 | GAMEPLAY-SAME | 1 [f3578+1] | 1, the same | GAMEPLAY-SAME |

- **No verdict of timing falls.** All eight are SYNC-ONLY with the end regions same, by either form of the tool. The triage
  is the same in both forms too, with the port's end at +0.
- **What the missing pad did** was add warps: nine on 127 and two on 101. The other six legs do not feel it.
- **The triage of 54 and 127** reads GAMEPLAY-SAME now and DIFFERENT in the rows. The pad is not the reason, since the
  form without it reads the same: it is what changed in the port and the tools since those rows were written, not traced to
  one change.
- **127's first warp, f38+4, is gone** in both forms. The row blames the leg's cut inside a walk; with the pad given, the
  port needs no warp before f21021, so the cut costs nothing.
- **What the warps left sit on:** f7174 (101), f27003 (124) and f21021 (127) are the picture's return after a load (`$0119`
  00 -> 01); f3578 (136), f120952 (102) and f32041 (127) a fight's exit (`$95D5` -> 80); f21658 (127) a fight's first window
  (`$95D5` -> 02).

This grades the values and the frames, not the pictures.

## Side quests: Fiona's Forest (2026-12-13)

What opens it, read from the ROM (not from a guide). Fiona's talk (09E obj8 fn1) branches on `$7F00F7` bit 1 (op `16 F7
02 06`; C0/63E6 reads `$7F0000 + index`, bit 7 of the mode byte would add $100): clear, she says string 102 or 103 (the
trees, no Marco); set, Marco is home and string 106 plays once (`$7F01AD` bit 7), 104/105 after. The same bit hides
an object in the Zeal Palace (191 obj11) and gates C2/7BC4 (`C2Scene_TestUnk7F00F7Bit1`). Its only writer is the
woman with the Guru of Time's sapling, 1A8 (the Commons) obj25 -- `C0 B6 06` the choice box (string 182), `1A 02 08`
"Plant it, with hope." -> string 184 and `65 01 F7` (`tools/ct.py script` misreads `C0`'s length and hides the store;
the raw bytes are at the object's fn1 +0x0D). She is there only from story D2 (fn0 `16 00 D2 03 03`: KILL while the
storyline is below D2), so the route's own pass through the Commons (leg 123, story CD) cannot meet her; a branch of
137 (story D5) can. The world's Sunken Desert record (600 A.D., cells (22,44) / (22,45), destination 09F) is OFF (bit 7
of its first byte clear) until the bit is set.

How a world entrance is reached (for the next ones): the scanner C2/3264 looks at the cell only after the lead's arrival
sets `$0282` bit 0 (C2/375F, `CtWorldLeadArrive`), and that needs bit 2 on BOTH 8-px map tiles (x/8 - 1, y/8 - 1) and
(x/8, y/8 - 1) of the lead's position (`$0283/$0285`); the cell it then scans is `$0283 >> 4, $0285 >> 4`. The desert's
spot is (360, 712): (352, 704), on the record's cell, finds nothing. The Commons' is (1128, 368), reached from below.

`137f_sapling_planted` (7166 frames, a branch of 137): leg 137b's pad to the time gauge with one Down more (12000 B.C.,
1F6@5371, as leg 138), the flight to (1160, 408) and the landing (leg 138's own), up 32 and left 32 to (1128, 384), up
16: 1A8. Up the Commons as leg 123 walks it, to the woman's left and over her (she stands 14 px lower), A, the boxes,
Down, A: `$7F00F7` = 02. **SAME** on both clocks, the end picture 0 px.

`137g_fiona_marco_sunken_desert` (4999 frames, from 137f's end): out of the Commons, onto the Epoch, Y (the gauge on
the world map), Up, A: 600 A.D. at the same position; the flight to (336, 624), the landing; the exchange (Y, Ayla's
row, A, Right, Down, A: Robo for Ayla); Fiona's Villa (A on its cell from (392, 664)), Fiona's talk by its boxes (Marco
is home); out, to the desert's spot, A: 09F. **SAME** on both clocks, the end picture 0 px.

`137h_sunken_desert_to_retinite` (23451 frames, from 137g's end): up onto the whirlpool, 0A0; its sand flows (the lead
runs against it, B held); three ambushes out of the sand (enemy 65 Mohavor x3, 400 HP each; the pilot with
`PILOT_ANY=1 PILOT_TECH=1,2 PILOT_HEALTECH=0:0 PILOT_HEAL=50`); the menu between them (the Lapis, Marle's Cure 2); down
the west side and along row 24 past the last ambush to the south exit (15, 30): 0A1; the menu again (Cure 2 on all
three, an Elixir on Magus); down the ladder to (7, 12), short of Retinite. **SAME** on the cartridge's clock (the end
picture 0 px). On the port's own clock DIFFERENT: fight 2's exit lands a frame later (the SPC lattice's timing class,
CLAUDE.md 2026-11-07), the pilot's inputs fall out of step in fight 3 and the party is lost.
What it found: the ambush writes the conveyor momentum `$7E:1D2A = 0000` with op 4B as it takes control, and the port's
collision image kept its own copy, so its lead slid on and the room staged one Mohavor where the cartridge has three
(src/app/field_collide.c now takes the momentum from the scene's WRAM and hands it back; [collision.md](collision.md) 3d).

`137i_retinite_marle_ayla` (15700 frames, from 137h's end): 0A1's scene (Robo: the monsters cause the desert), control on f812; the
exchange (Y): Ayla for Magus and Crono for Robo (the cursor stays on the reserve column after a swap; Right / Left keep
the row) -- Marle, Ayla, Crono, the party the guides give; into obj2's zone (x 7-11, y 11-15: run, B, against the sand)
while obj1's roll shows the pincers there (obj16 fn4: 0C obj2 / BD / 0B obj2): song 29, `D8 92 C0`. The fight, read off
the AI scripts (CC/8B08 table; 3A at CC/980A, B5 at CC/B28E, B6 at CC/B319) and the cartridge's RAM:

- the parts (B5 4800 HP, B6 5000) take blows only while a water spell holds byte `$3E` of their block at 7F: reactive
  cond `15 20` -> op 11 (`$3B` = 01, `$3E` = 7F, `$3C` = 32); hard is FA (B5) / FF (B6), a blow then takes ~10;
- the core 3A (1000 HP) spends ~215 of its own HP a turn (tech B1) to heal a part by ~210, and dies of it on its fifth;
- with the core gone (cond `04 00 3A 01`) every blow that is not water adds `$3E` back (op 14: +30 on B5, +20 on B6),
  and B6's turns become its strong techs; B5's do once one of the three is gone (cond `05 02`).

Marle, Magus and Robo lost it six ways (Magus's Ice 2 kills the core; without the core the last part outlasts the
party). The route's fight: Marle's Ice whenever the target is hard (`PILOT_SOFT=0:2:3E:7F`), Haste on Ayla and Crono
(`PILOT_BUFF=0:4:1,0:4:2`), Crono's Confuse (`PILOT_TECH=2 PILOT_TECHROW=2:6`), an Ether under 10 MP, Cure 2 under 50%,
targets B5, B6, 3A: both parts fall with the core still alive (f+12109), the core last; 2600 exp, Ayla's box, control at
(13, 10). **SAME** on both clocks, the end picture 0 px.
The pilot (tools/battle_pilot.py) gained `PILOT_SOFT`, `PILOT_BUFF`, the enemies' HP on each line, the pad kept in
`<out>.pad` as it grows, and it ends on a lost fight (every seat at 0 HP), as tools/playthrough.py's route walk does.

`137j_fiona_robo_stays` (2026-12-17): the exchange (Robo for Crono), 0A1's ladder -- the sand's push lets the lead up
only on the up-left diagonal (`50`), plain Up holds still --, its exit (4,5), 0A0 across running to (15,6), 1F1, Fiona's
Villa (09E), the talk with Fiona by its boxes, Robo stays: back on 1F1 with Marle, Ayla and Lucca. DIFFERENT on the
first compare, two port bugs, both fixed:

- **The working Robo in the wrong colours (280 px, static).** C2/23BA runs C2/26D6 (`$7F:01F0` -> `$1BA7`, 16 bytes)
  before the loader C2/2C1D, and the loader's C2/2DE1 reads `$1BA8` bit 7 to put the extra palette (C6:FEA0's entry 3) on
  row A (0A60) or row B (0A80) of the CGRAM shadow. The port copied the block after its loader, so the row followed the
  LAST visit's flag: the palette landed on row B, the row the working Robo draws with. host_world.c worldEnterAt.
- **A touch counts into an exit's fade (the clock's tape off at store 33165).** The lead's last steps over 0A1's exit
  object (4,5), whose touch function is `E8 FF`: the cartridge runs it on f665, f671 and f677, `$01EB` = 0C until f680;
  the port cleared its latch on every frame of a fade, a rule of its own. field_flow.c; field_touch_preempt.md sec. 12.

SAME on both clocks after them, the end picture 0 px; checks `playthrough-branch-fiona-robo-stays-*` and
`leg-sound-touch-counts-into-an-exits-fade-vs-cartridge`.

`137k_fiona_shrine_campfire` and `137l_lucca_red_gate` (2026-12-17): SAME on the first compare, on both clocks, the
end pictures 0 px. 137k: the Epoch boarded on 1F1, the gauge to 1000 A.D. (`2:4` opens it, Up, A), landed on 1F0, into
Fiona's Shrine (039), A on Robo, the scene by its boxes to the campfire (1B4) and Lucca's waking (party 02 04 03).
137l: Lucca alone -- 1B4's right exit, the red gate in 053, her room (00A), the stairs (003), the machine room (004).
The console is object 12 at tile (9,14): A from (8,14) facing right opens its box, A closes it, then the script waits on
the live pad (ops `2D` / `38` L, `34` A, `39` R, `34` A; a 2-frame tap is missed, 10 frames held each is read); Lara is
saved (`$7F:007C` bit 7). Back through the gate, A on Robo in 053, the morning by its boxes, 1F0 with Crono, Lucca and
Robo. Checks `playthrough-branch-fiona-shrine-and-red-gate-*` (mutation: op 38 on R's bit).

Fiona's Villa is played to its end. Left of the side quests: the Sun Stone, the Northern Ruins, the Giant's Claw, the
Geno Dome.

## Side quests: the Geno Dome (2026-12-18)

`137m_geno_dome_door` (3380 frames, from 137l_lucca_red_gate's end): from 1F0 down and right onto the Epoch (from
(384, 680) the forest's edge stops the lead; down first, then right to (408, 696)), A; the gauge two eras up: 1F2,
2300 A.D. The world's records at `$7E:7E00` there (names from C6/F400): the Geno Dome is name 48 at cell (72, 46),
destination 0F8. The Epoch lands at (1120, 760) (A at (1152, 776) or (1184, 760) does not); the lead's arrival at
(1160, 736) finds the record ((1152, 744), on the same cell, does not set `$0282` bit 0). In 0F8 (scene 248) the
console obj8 at (112, 872) is reached from below ((112, 887), Up: the room stops the lead at y 887). Its fn1: `D2 03`
(Robo in the party), `20 08` / `12 08 03 00 11` (the lead is Robo, else skip): not him, so box 43 "Please follow me."
and `C8 00`, the order menu (B after 60 frames leaves it unchanged; A on Crono, Down, Down, A swaps him with Robo).
A again with Robo in front: the console's scene by its boxes, the door (10, 53) to 0F9 opens. **SAME** on both
clocks, every change on the same frame, the end picture 0 px.

`137n_geno_dome_conveyor` (18520 frames, from 137m's end): Y, Lucca for Magus (Down, A, Right, Down, A, B; the
conveyor's Proto 4s carry a physical defence of 7F and wiped an attacks-only party); down, right, up through the open
door: 0F9 (its box); up the room (obj1 watches the lead's row, `22` / `12 07 33`, and changes the location): 07E, the
conveyor. Scene 126's obj0 runs its fights (`D8 90 C0` / `D8 92 C0`), counting them in loc[6] (`77 06`, `12 06 04` /
`12 06 06`), then `E1 FA`: 0FA, where the lead lands on a conveyor tile and rides it up. Five fights, won by
tools/battle_pilot.py with `PILOT_ANY=1 PILOT_TECH=1` (Magus's Lightning 2) `PILOT_HEALTECH=0:4 PILOT_HEAL=55
PILOT_ETHER=10`. **SAME** on both clocks, every change on the same frame, the end picture 0 px.
What it found, two port errors:
- The fifth fight (Debuggests 56 and Proto 4s 8B in slots 3, 4, 5, 6, 9, 10): Magus's Lightning 2 ended 5 frames
  early. Its script's track 4 plays a pose on every victim of the `$A018` list (`26 0E 02`, `06 03`): C1/4D79 walks
  `LDA $A018,X` up to a byte with bit 7, and the other parking ops' waits (C1/4E62, C1/57CB) the same. The port walked
  its per-track role copy, which holds the list's first four, so the fifth victim (slot 10) took no publish slot from
  the pose engine C1/423A, and Magus's own poses came 2 frames sooner each (cartridge `$9679` 03 04 05 06 09 0A 01, the
  port 03 04 05 06 09 01). src/core/battle/battle_script_place.c battleAscRoleOf now reads roles 4 on from the WRAM table (`$A014 + k`),
  for the list walks and the role-indexed point and facing modes.
- 0FA's arrival: the lead stands on a conveyor (`$7E:1D2A` = 00F0 from the scene's op), and the port moved him one
  frame early (2 px on the first lit frame, the cartridge 1). The load's last frame is C0/2848's `JSR C0/286C`, which
  ends in its own vblank wait (C0/28A4); the ramp's first C0/881E (C0/2854) is on the next frame, with `INC $19`. The
  port ran its controller on that entry frame. src/app/field.c now holds the loop's legs off on it (`loadFadeEntry`), as it
  already held the VM tick.

`137o_geno_dome_charge` (6936 frames, from 137n's end): 0FA's box, the exit (23, 53) to the hub 100 (arriving at
(27, 46)); Robo's Cure Beam from the field menu (X, Right, Right, A, A, Down, A on the target); the switch obj10 at
(28, 43), A from below facing up, toggles `$7F013D` bit 0 and opens the pod (26-27, 40-43); the station room's fight
(obj31, `$7F013F` bit 2, won by tools/battle_pilot.py with `PILOT_ANY=1 PILOT_TECH=1 PILOT_HEALTECH=0:1 PILOT_HEAL=55
PILOT_ETHER=10`); up into the station pod from (25, 27): obj25 sets the charge `$7F013C` bit 6 (the spark obj9 follows
the lead; leaving the pod to the left clears it, leaving down keeps it); the run (B held) to (27, 45) and up into the
open pod, where the power door obj26 sets `$7F013E` bit 0 and opens the door (23, 41); room 101 and its two chests (a
Full Tonic, 50000 G). **SAME** on both clocks, every change on the same frame, the end picture 0 px. No port error.
One seed artefact: the leg starts while 0FA's box is still typing, and the port's box reached its wait a few frames
later than the cartridge's (f52 against f20) -- an A on a typing box sets `$0134` to FFFF and the switch's A that
follows was spent; the leg's first A waits to frame 60, past both.

`137p_geno_dome_first_doll` (10585 frames, from 137o's end): out of 101 into the hall 100, west and north: the Laser
Guards (D9) fight (obj31, `$7F013F` bit 3; Pilot `PILOT_ANY=1 PILOT_HEALTECH=0:1 PILOT_HEAL=55`, attacks only: with
`PILOT_TECH=1` the pilot sat on Magus's greyed Lightning 2 -- 5 MP for 8 -- for 14,000 frames, a fight no player
plays); Robo's Cure Beam from the menu; A on the left and right switches (obj14 / obj16, `$7F013D` bits 4 and 6: obj0
fn3 opens the pod at (8-9, 13-14) when bits 4 and 6 are set and 5 is clear); the station's charge and the run (B) to
(9, 15), up into the pod: the power door obj27 (`$7F013E` bit 2) opens (5, 12); north to (5, 7): the doll obj23
(`$7F013C` bit 2) and, six seconds later, obj50's Speed Tab (item CF, `$7F014B` bit 0). **SAME** on both clocks, every
change on the same frame, the end picture 0 px.
What it found, one port error: an enemy turn whose handler resolved no target (`$AECB` = 0) runs no action in the ROM
(C1/8E23 `LDA $AECB / BEQ C1/8E78`), even after C1/8DE4 re-draws a PC; the port attacked that PC. At f4846 a Laser
Guard's tech 14 hit Magus on the port, the gauges froze 173 frames, and the fight ended 18 frames late with Robo one
HP apart. battle_ai_interp.md sec. 27; src/core/battle/battle_action.c battleOpenAction `enemy-notarget`.

`137q_geno_dome_third_power_door` (20733 frames, from 137p's end, 2026-12-20): the hall 100 has two halves the
start cannot join on foot: the gate at (38, 17-19) shuts the east side, and the conveyor (cols 34-35) runs south. The
elevator room 07F has no exit records: stepping into the car carries the lead between fixed pairs -- the hall's bottom
(39, 41) and 10C (42, 33), the hall's top (43, 5) and 10B (55, 31). So: down to (39, 41), 10C out at (38, 31) into the
shaft 080 (its box), up to 10B, its fight (route_walk's Pilot), 10B's car to (43, 5); A on obj12 at (32, 9) from below
(`$7F013D` bit 2: the conveyor now runs north); A on obj13 at (40, 17) (bit 3: the gate opens); the menu: Robo's Cure
Beam on Crono twice and Robo; west on row 19 (B) past the conveyor; A on the wall pod obj11 at (26, 17) (bit 1: the pod
at (24-25, 16-17) opens); down the conveyor against its flow (B), round to the station room (its fight on the way), up
into the station's pod (obj25: the charge, `$7F013C` bit 6) and the run: the spark obj9's 96 steps (`$7F020E`) last
~700 frames of running, and the way round (down the room, east along the bottom hall, up to the conveyor, north on it,
west to the pod) needs nearly all of them -- running straight it ran out at the conveyor's top; diagonals where the hall
is wide (out of the room, toward the corridor at cols 43-44, onto the conveyor) gave the ~60 frames. Into the pod: the
power door obj28 sets `$7F013E` bit 1 and opens (21, 17). **SAME** on both clocks, every change on the same frame, the
end picture 0 px (port -1). No port error.

`137r_geno_dome_west_wing` (29618 frames, from 137q's end, 2026-12-20): up through (21, 17) to the room above, its two
chests (A facing right at (24, 7): a HyperEther; (24, 6): a Full Ether); down the conveyor against its flow and into 102
by the pod (40, 29): the Proto 4s' fight, then its chests from (60, 22) and (60, 21) facing right (a Lapis, an Elixir);
north again and up to the hall's top: A facing left at (34, 3) on the hidden way, obj48's Magic Tab; 07F's top car to
10B, the shaft 080 down to 10C and west through its fights and the robots' boxes, Robo's Cure Beam between them, to the
room of the two consoles (9, 25). The first try of the west wing's second fight was lost (the party came in at a third
of its HP); healed first, the pilot won it. **SAME** on both clocks, every change within the leg's offsets, the end
picture 0 px (port -2). No port error. Authoring note: the leg was written in pieces; replaying the whole pad from the
leg's start in one run reaches the same game (location, place, HP, gold, flags) with 439 timing bytes apart ($0400,
$01F8...), and the saved end state is that one run's.

`137s_geno_dome_robot_escort` (15763 frames, from 137r's end, 2026-12-20): 10C's car down to the hall's bottom; first
west to the southwest room for its fight (`$7F013F` bit 0) -- a fight during the escort reloads the hall and the robot
obj8 goes back to (21, 8) (its fn0 places it there until `$7F013C` bit 7); north up the conveyor and A on obj8 from
(21, 9). Its fn2 walks it to (21, 19), then op 95 (move toward the lead's slot) runs until it stands at the southwest
room's other robot: it moves straight at the lead and stops on whatever wall is in the way, and the conveyor's side
tiles block it (`$30C0` bit 1). The way that worked: the lead east on row 19, then up the reversed conveyor to its top
(the robot steps onto the belt after him), down to the bottom with Down+B held while the robot walks down against the
belt, east on row 32, down the corridor at cols 43-44, west along the bottom hall, north into the southwest room beside
the other robot: obj8 stops facing it, `$7F013C` bit 7. The chest on the left from (5, 33): a Vigil Hat; A facing
left from (8, 32) on the doll obj22: `$7F013C` bit 1. **SAME** on both clocks, every change on the same frame, the end
picture 0 px (port -1). No port error.

`137t_geno_dome_atropos` (18925 frames, from 137s's end, 2026-12-20): out of the southwest room to the hall's bottom
car, up to 10C; the chest at (45, 44) from (45, 45) facing up (a Lapis); a HyperEther on Robo from the item menu (its MP
back to 69 for Cure Beam). West along 10C's bottom row the scene starts at (31, 44): the robot at the console, Atropos.
A plain idle never ends it (scene_play left control off for 8000 frames): every box waits for A, taken here every 42
frames (72 presses before the fight). The fight is Robo alone in seat 0 against Atropos XR, played by the pilot with
Cure Beam under 55% (PILOT_ANY=1 PILOT_HEALTECH=0:1 PILOT_HEAL=55, ~10,800 frames). After it the scene again (29 more
presses): Atropos' memory restored, her Ribbon on Robo (Speed +3, Magic Defense +10), control back in 10C. Graded SAME on
both clocks.

`137u_geno_dome_dolls` (8174 frames, from 137t's end, 2026-12-20): the lasers north of Atropos' room are opened by
obj9's touch function at (32, 41): op 23 reads the lead's facing (up) and op 30 branches on B held ($00F8 bit 1, C0/66B3);
then $7F013E bit 3, Robo leaps to the switch and obj0's tile copy E5 opens the corridor. North: a MegaElixir (27, 31),
the Magic Tab obj38 ($7F014B bit 1). The west column: 15000 G at (2, 41); its door to 10D (the processing plant's scene,
boxes with A), 10D's east exit to 10C (16, 30) and the Full Ether at (19, 30); back through 10D, the ladder at col 13 and
the west wing's pods: A facing up at (4, 23) and (15, 23) set $7F013C bits 4 and 5 (the dolls). Graded SAME on both clocks.

`137v_geno_dome_mother_brain` (12240 frames, from 137u's end, 2026-12-22): the dome's end. From the pods down to the
save point obj36 at (44, 35) and a Shelter (Crono had 1 MP, Magus 5); back and through the north gate (row 19, cols
8-11). There is no exit record on the way: the hall north of the gate is the same location, and obj30's loop (0x0906)
waits for the lead at x < 16 and y < 14. Its scene (obj31-33 the three Displays, three op FE shapes, op F1), 14 boxes
with A, and op D8 82 C0: the Mother Brain BE (5000 HP) and three Displays B7 (1 HP each). While a Display stands she
hardly attacks and the Displays heal her (up to 1000 a turn each): plain attacks never got ahead of it. With all three
down the heals stop and her blows take 80-330 HP from each of the party a round. Seven pilot runs from the same frame:
Crono's Confuse with Magus's magic won (two), Spincut with his magic lost (two), Confuse without it lost (one), plain
attacks and the Displays left standing were stopped undecided (two). The leg keeps the shorter win: Lightning 2 takes
the Displays with its first cast, Confuse does about 1200 a round, and she falls in the third round. After it her last
box, `$7F013B` bit 4, the Terra Arm and the Crisis Arm (ops CA 38 / CA 39), the lines of Robo and Magus, and op E1 at
0x09F1 to 1F2 (2300 A.D.), the wrecked dome and the Epoch. 3000 G, Robo to level 38. **SAME** on both clocks, every
change on the same frame, the end picture 0 px (port -1). The grade looks at the end picture only; a comparison of the
pictures inside the leg (every 8th to 20th frame, the return from the fight frame by frame) found three port errors,
reported 2026-12-22 and all three FIXED 2026-12-23 in https://github.com/TemplarServant/BelthasarProject/pull/416 (what is
said below of the port is the port before it; after it the same pictures are 0 px). Picture N is the one after N frames;
`--monitor`'s row for the same frame is N - 1:
- **The Displays' beam comes back after the fight** (loc 10C, from the port's picture f11037 until the fade-out;
  1900-9200 px a picture). Before the fight op FE (C0/3F26) and `F1 68 00` (C0/3D07) leave the quad window on with
  `$0BE0` = 17 and `$0121` = 68. The fight's return C0/0304 calls `JSR C0/A33B` at C0/0316, which decodes the whole map
  header again: C0/A40B-A412 stores the header's byte 5 (00 here) into `$0BDF` and `$0BE0` (picture f11037),
  FD/C6F0-C6F3 and FD/C840-C843 ship it into channel 6's rows (`$7F:152C` / `152E` = 00), and the quad draws nothing.
  The port's `fieldResumeRebuild` part 1 (src/app/field_battle.c) runs A33B's decompression, its cells and the exit plane,
  not the header decode C0/A36A-A4FD: C0/0905's page copy brings the 17 back and nothing stores the 00.
- **The whole screen is yellow for 14 pictures as the fight ends** (loc 10C, f11024-f11037; 50188 px), and the port
  draws none of it. The fight's exit tail D1/F4C0 builds the field's HDMA tables (D1/F4E2 `JSL C0/0005`) and D1/F4E6
  `STA $420C` turns them on, through the interrupted code's data bank: with DB 00, inside C0/1BE6's upload chain in C7
  (f11024-f11036). Channel 6 then ships CGADSUB 17 and the colour (8,8,0) while WOBJSEL and CGWSEL still hold the
  fight's 00 and 02, so the math is not held to the window. On f11037 the NMI comes with DB 7E, no HDMA runs and the
  registers keep the last values; the field's NMI writes WOBJSEL and CGWSEL (C0/EC28, C0/EC3A) for f11038. The length is
  the upload's; whether the tint is to be drawn is open.
- **The damage number loses the wrong digit** on three pictures of the fight, f6321, f8112 and f9892 (78, 77 and 71 px).
  Picture rows 80-85 hold 35 sprite tiles and the PPU draws 34: it fetches the sprites in range from the last slot found
  to the first (snes/ppu.c), so the lowest slot's tile goes, here slot 13, the first digit. The port has the same rule
  (src/app/field.c `battleObjCellLimits`) but takes the last recorded piece as the lowest slot, and `battleFxPopupRender`
  (src/render/fight_sprites_fx.c) records the digits left to right: it loses the last digit.

`137w_sun_palace` (16720 frames, from 137v's end, 2026-12-23): the Sun Stone, first part. It was the cheapest quest left to
reach: 137v ends beside the Epoch on 1F2, and 2300 A.D.'s entrance list holds the Sun Palace (0FB) with no story gate on the
way, while the Giant's Claw and the Northern Ruins each need an errand in 600 A.D. first. Down to the Epoch, a short flight
left and down, and off it on the palace's island. Y: the party exchange, Ayla for Crono (03 00 06 -> 03 05 06). X: the Terra
Arm and the Ruby Vest (fire) on, a Shelter (C8 13 -> 12). In 0FB up to the light: the Son of Sun (12000 HP) and five flames
(30000 HP each). Its script marks one flame at random (tech B1) and the shuffle AD sets that flame's `+$3C` to 62: a plain
attack on it goes through to the body (about 215), one on any other flame is answered with fire; the body falls at 10000 HP
or less. The marked flame is read off the cartridge's blocks before each round here; the pad is fixed, and it holds because
the rolls are the cartridge's. Then the Moon Stone (item DE) from (16, 10) facing up, `$7F013A` = 03, and out to 1F2. Gold
150874 -> 152874. **SAME** on both clocks, every change on the same frame but the last hand-back of control (f16095 for
f16094), the end picture 0 px (port -1). A comparison of the pictures inside the leg found two port errors, both fixed in
this branch and both of the menu on the overworld:
- **The menu after a party exchange took the exchange's song task again**: 71 black frames for 40, and song `14 3E` posted.
  The mode is the call's (C2/2545-2550); the port's switch outlived the visit. menu2_form_screen.md 2.14.
- **Every overworld menu moved the map two or three passes on**, and its fades were a host clock: menu2_overworld_entry.md,
  "The two waits". 3,350-4,044 px of dust in every picture on 1F2 after a menu; 0 now.

`137x_moon_stone_left` (5530 frames, from 137w's end, 2026-12-23): the gauge five steps down to 65,000,000 B.C. (1F3), the
Sun Keep (147): A on the light, "Leave the Moon Stone?", DE leaves the bag and `$7F013A` bit 2 is on. The gauge three steps
up to 1000 A.D. (1F0) and into its Sun Keep (040): the stone is gone, bit 3, `$7F0139` bit 0. Back out. **SAME** on both
clocks, the end picture 0 px (port -1).

`137y_moon_stone_back` (8205 frames, from 137x's end, 2026-12-23): the elder of Porre has the stone. The Snail Stop (035)
sells the Jerky for 9900 G (gold 142974); in 600 A.D. (1F1) the mother in 09A asks for it, and the second answer, "I'll give
it to you.", sets `$7F01D2` bit 2 (sold, the elder keeps the stone). Back in 1000 A.D. the elder (032) gives the Moon Stone
back by his boxes: DE, `$7F013A` bit 3 off and bit 4 on (17). **SAME** on both clocks, the end picture 0 px (port -1).

`137z_sun_stone` (8504 frames, from 137y's end, 2026-12-23): 040 again, the stone left once more (bit 5); the gauge two steps
up to 2300 A.D., Y: Lucca for Ayla (0FF's altar asks for her: the scene runs only with Lucca in the party); the Sun Keep
(0FF): the Sun Stone (item DF, bit 6) and op DF to Lucca's house (004), her scene by its boxes: the WonderShot (28)
and the Sun Shades (BA), `$7F013A` = F7, and op E1 to 1F0 beside the Epoch, party 03 02 06. **SAME** on both clocks, the end
picture 0 px (port -1). Pictures sampled along the four legs with both fixes in (every 60 to 160 frames): 109, 69, 119 and
131, all 0 px but one -- f3810 of 137z, 4004 px, the walk after the exchange, whose return is two frames late in the port
(the song's upload, the timing class). No port error in 137x-137z.

**The Rainbow Shell** (137aa-137ag, 2026-12-23, #36), from 137z's end, written on the rule's cartridge. The flags are the
scripts' own (`65 nn` sets a bit of `$7F00xx`, of `$7F01xx` with bit 7).

`137aa_tomas_grave` (8975 frames): Choras. In 600 A.D. Toma (0BC) leaves his Pop with the party (item E3, `$7F01A0` bit 1);
in 1000 A.D. it is poured on his grave on the western cape (03F): his ghost shows the Giant's Claw on the map of 600 A.D.
(`$7F01A3` bit 7), and the Speed Tab beside the grave is taken. **SAME** on both
clocks, the end picture 0 px (port -1).

`137ab_giants_claw` (8226 frames): 600 A.D. and the Epoch beside the cave (0C3); Crono for Lucca with Y, a Shelter. Toma's
note, the buried Tyrano Lair's hall (129) with its lines, and the first ambush of 0C3. **SAME** on both
clocks, the end picture 0 px (port +0).

`137ac_rust_tyrano` (28964 frames): the pits of 06E, 0C4 and its Power Tab, 128, the plate and the switches of 06D, and the
Rust Tyrano in 0C5, won with Crono's and Magus's techs (two Full Ethers and an Elixir); the shell behind it (`$7F01AF`
bit 1). **SAME** on both
clocks, the end picture 0 px (port +0).

`137ad_guardia_trial` (13963 frames): the scene the shell calls brings the party to the King of 600 A.D. (078), who keeps it
(`$7F00A1` bit 6); the Epoch to 1000 A.D., Marle for Robo (the court's door asks for her), a Shelter; Guardia Castle and the
trial's first sitting (1B6), Marle put out of it (`$7F0069` = 2). **SAME** on both
clocks, the end picture 0 px (port -2).

`137ae_shell_in_the_basement` (18431 frames): the treasury (01A): the guards' ambush (`$7F0050` bit 3), the Naga-ettes' fights
and three chests; the basement (1B8): three chests, its ambush, the shell and Queen Leene's letter, the Prism Shard (item D8,
`$7F00A2` bit 7); back up to the court's door. **SAME** on both clocks, the
end picture 0 px (port +0).

`137af_yakra_xiii` (29495 frames): the court again: the Chancellor is Yakra XIII (op D8 94 C0), beaten; the King and Marle
(`$7F0050` bit 6), then Melchior in the throne room (015, `$7F00A7` bit 6). **SAME** on both clocks, the
end picture 0 px (port +0).

`137ag_prism_dress` (11304 frames): Melchior in the basement: the Prism Dress of the shell (`$7F006D` bit 5), the Prism Specs and
the Rainbow of the Sun Stone; the Yakra Key off the court's floor (item E1, `$7F0050` bit 7) and the true Chancellor out of the
chest in 1E8 (`$7F00A7` bit 7); out to 1F0. **SAME** on both clocks, the
end picture 0 px (port +0).

Pictures every 120-250 frames inside the legs, on the cartridge's clock; what was not 0 px:

- 137ab f1800 and f3000 (23,247 and 24,725 px): a port error, issue 451. After a menu C2/2C9E puts `$7E:A916` back at A925 and
  the port's own copy stayed where the walk had left it: 600 A.D.'s mist on other lines. 0 px with its fix (its own branch).
- 137ad f120 (2,048 px): the light over the shell in 0C5, only when the port is seeded at the leg's start. Played on from
  137ac's start the pictures are 0 px (137ac's f28984, f29024 and f29054, past its end).
- 137ad f5280 (2,998 px): timing, the return from the overworld's menu one frame short in 1000 A.D. (menu2_overworld_entry.md,
  "Open"): `$24` and the sea are a pass ahead under a fade that stands on the same frame.
- 137af f21900-f22460 (574 px each): a port error, issue 456. Yakra XIII's last blow fells Marle and he dies on it; the port
  drew her fallen cells with the tiles of the pose before, CF/E510's upload (`$A118`) missing. 0 px with its fix (its own branch).
- 137ag f5280-f5880 (1-110 px) and f9000, f9240 (82 px): timing, the torches: `$051D` is two to five runs ahead in the port.

**The Northern Ruins with Frog** (137ba-137bg, 2026-12-23, #36), from 137z's end, written on the rule's cartridge.

`137ba_choras_tools` (12173 frames): Frog for Lucca with Y in Choras, 600 A.D. The carpenter (0BC) has lost his tools
(`$7F019E` bit 4); in 1000 A.D. his descendant (03E, bit 5) lends his own, the wife (03D) hands them over (item DA, bit 7);
back in 600 A.D. the carpenter takes them (bit 6) and, at home (0BA), starts on the ruins (`$7F019F` bits 1 and 0). **SAME** on both clocks, the
end picture 0 px (port -1).

`137bb_ruins_west_wing` (19477 frames): the ruins (041) and the carpenters' scene; the west wing (042): the Sentries (enemy 32,
1280 HP) two, two and four at a time (op D8 90 40), with two Lapis and a Full Ether between the second fight and the third;
the wing cleared, `$7F019F` bit 5. **SAME** on both clocks, the
end picture 0 px (port -2).

`137bc_cyrus_grave` (16975 frames): a Shelter outside; 2000 G to the carpenter for the stairs (`$7F019F` bit 2) and the scene in
041; up the stairs to Cyrus's grave (049): with Frog in the party the ghost speaks, the Masamune takes its true form
(`$7F01A3` bit 6, `$7F01F4` bit 6) and the epitaph changes; out to 1F1. **SAME** on both clocks, the
end picture 0 px (port -1).

`137bd_ruins_east_wing` (12216 frames): through 043 to the broken east wing (044) and its three fights (Magus's second tech
on all, Frog's heal); the wing cleared, `$7F019F` bit 6. **SAME** on both clocks, the end picture 0 px (port +0).

`137be_ruins_east_wing_repaired` (22441 frames): a Shelter outside; 2000 G more to the carpenter (0BA, `$7F019F` bit 3) and
his men's scene in 041; the mended 044, the fight of 045 (`$7F019F` bit 7) and the two of 046 (`$7F01A6` bit 6). The
pendant's three sealed boxes (044 at (58,11), 046 at (23,40) and (25,40)) ask "Take out the contents?": No, so that they
grow (`$7F01A6` bits 3, 4 and 5). Out to 1F1. **SAME** on both clocks, the end picture 0 px (port -1).

`137bf_ruins_1000_ad` (14014 frames): the Epoch one era up, the ruins from 1F0 (`$7F01A3` bit 3). The grown boxes: the Moon
Armor (6D), the Shiva Edge (0E) and the Valkerye (19), `$7F01A9` bits 5, 6 and 7; the Power Tab of 043 (`$7F01A9` bit 4),
the Elixir of 044 and the HyperEther of 042 (`$7F01AC` bits 2 and 0), the Magic Tab by Cyrus's grave (049, `$7F01A4`
bit 7). Out to 1F0. **SAME** on both clocks, the end picture 0 px (port -1). 045's script places a Magic Tab too
(`$7F01A9` bit 3) at tile (37,39), which on the ruins' shared map is the grave's room: 045 has no way there, so it is not
taken.

`137bg_ruins_600_ad_again` (11547 frames): back to 600 A.D. The same boxes give their plain items without asking: the Nova
Armor (6B), the Kali Blade (0D) and the Siren (1A), `$7F01A6` bits 0, 1 and 2; the two chests give a second Elixir and
HyperEther (`$7F01AC` bits 3 and 1). Out to 1F1. **SAME** on both clocks, the end picture 0 px (port -1).

Pictures every 120-200 frames inside the legs, on the cartridge's clock: 0 px but on 600 A.D.'s map after a menu (137ba f2520;
137bc f2100, f2250, f2400: 26,000-28,000 px), a port error, issue 451: the mist's wave window `$7E:A916` was not put back at
A925 (C2/2C9E). The four are 0 px with its fix, which is in a branch of its own.
In 137bd-137bg, every 120-150 frames: 442 pictures, 0 px but three, 137be f2400, f2550 and f2700 (27,000-29,000 px), the
same mist on 600 A.D.'s map after the Shelter's menu: 0 px with the fix of issue 451 applied to this tree.

`137i_retinite` (the same fight with the route's own party, another session's leg, #306; 37771 frames, from 137h's end, 2026-12-17): the boxes on arrival (Magus: "...?"), right toward the
bones, Retinite's scene and the fight. The three: the core 3A (1000 HP) and the halves B5/B6 (4800/5000 HP). Their
records (CC/4700 + id*23) null every element (rec+16..19 = 00: C1/EF39's zero divisor) and carry a physical defence of
FA / FF (block `+$3E`, the byte C1/E678's defsel 0x3E reads). A water hit sets it to 7F on both halves, `+$3B` to 01 and
`+$3C` to 32. It was read off the cartridge's blocks before and after Magus's Ice 2 (`$60EB` / `$62EB`), and it holds
until the halves' own script raises it again (B6: 7F -> 9F -> FF after B5 fell). Won by tools/battle_pilot.py with
`PILOT_TARGETS=B5,B6 PILOT_TECH=2 PILOT_TECHROW=2:3 PILOT_HEALTECH=0:6 PILOT_HEAL=55 PILOT_ETHER=10`. PILOT_PRIO puts
Magus on Ice 2 whenever a half's byte reads 9F/BF/DF/FA/FF; otherwise Robo uses Robo Tackle, Magus attacks, and Marle
casts Cure 2 under 55%. The pilot played it in six 6000-frame stretches, and the whole leg replays in one pass. The
core falling does not end the fight; the halves do (gold +2000 at f36299, control back f37647). **SAME** on both
clocks, every change on the same frame, the end picture 0 px.

`137j_robo_stays_with_fiona` (2304 frames, from 137i's end, 2026-12-17): out of Retinite's room against the sand
(B held; Up+Left onto the ladder at column 5, then Left from (5, 5) into the exit (4, 4)-(4, 5) of the `$E5:0000`
table), up 0A0's flow to its exit (14, 6) and onto 1F1 at (360, 728); up and right to the villa, A; under Fiona, A:
her scene by its boxes. Robo stays (party 010603 -> 010683 -> 010602, Lucca in; `$7F:019E`, `$7F:01F0`, `$7F:01F1`
change). **SAME** on both clocks, the end picture 0 px.
What it found: back on 1F1 the port drew a sprite at (32, 40) in another sprite's colours (279 px). The world
loader runs C2/26D6 (the flag block `$7F:01F0` -> `$1BA7`) at C2/23BA, before the `$027C` dispatch whose arms call
C2/2C93, the sprites' and palettes' load. There C2/2DE1 reads `$1BA8` bit 7 for where 1F1's Black Omen palette goes
(`$0A60` set, `$0A80` clear). The port copied the block after its own load, so `$1BA8` still held the first visit's
flags and the palette landed on `$0A80`, over OBJ palette 3. src/app/host_world.c now copies the block before the load. On
the cartridge's clock the tape reports an SPC store mismatch at store 100 (`$2143` 04 against FF); the leg grades SAME
all the same.

`137k_robo_400_years` (7640 frames, from 137j's end, 2026-12-17): from 1F1 at (408, 680) down onto the Epoch, A; the
gauge one era up (Y, Up, A): 1F0, 1000 A.D. Left and down to land at (360, 728), up 110 frames to the shrine's cell,
A: 039, Fiona's Shrine. What starts the scene, read from the ROM (scene 57, script 431): obj8 (the altar, sprite 194
while `$7F:019E` bit 1 is clear, at (888, 118)) has fn1 `16 9E 02 86 03`: bit 1 clear, it clears bit 3, sets bits 2
and 1 and plays Robo's 400 years; fn4 ends in `E1 B4 ...`, the forest 1B4. Only the A probe reaches it (C0/1CFC,
28 px along the facing, 12 across): the sides of the altar stop the lead 32 px away, and from the carpet the lead
must walk up to (888, 139) first (from (888, 163) the press finds nothing). Then the boxes; the night in the forest
(1B4@4120, party 010602 -> 020403), control back at f7570. **SAME** on both clocks, every change on the same frame,
the end picture 0 px.

Left: Fiona's Villa's thread ends here (what follows in 1B4 is the night's own scene, Lucca's past).

## The whole route on the cartridge's clock: 166 of 166 (2026-11-27)

`python tools/playthrough.py cmp all -j --clock`: every leg from power-on to "The End" and the five branch legs are
SAME, each leg's storyline, party, gold, HP and control chains and its last picture the cartridge's. It is a check now,
`playthrough-legs-on-the-cartridges-clock`, beside the plain one (`playthrough-legs-vs-rule-cartridge`, the port's own
clock: 138 of 166).

The 28 legs DIFFERENT on the port's own clock are therefore all the SPC lattice's timing class and nothing else: 20,
24, 25, 33, 43, 51, 63, 85, 93, 94, 99, 100, 109, 116, 118, 124, 127 and, of the end's legs, 139, 141, 145, 146, 150,
151, 153, 154, 157, 158, 159. In each the port's own SPC ends a fade or an upload a frame or two away from the
cartridge's, a fight's exit moves with it, the play clock with the exit, and the rolls the clock seeds (C0/0C70's field
cursor, `$29AD` at a fight's boot) with the clock. The decision of 2026-11-07 stands: the game works the same way with
other rolls, and the tape is how a replayed pad is held to the cartridge's.

What the two lists do not grade: the pictures inside a leg (the `field-picture-*` and `playthrough-branch-*` checks pin
the ones found so far; the end's fight has four open samples, above), and sound (the `sound-*` family).

## The pictures inside legs 138-160 (2026-11-27, the audit)

One picture every 300 frames of the 23 legs, the port on the cartridge's clock: 4,537 samples, 4,487 at 0 px (five legs
whole: 140, 148, 149, 152 and 157 -- the nine fights, 531 samples). Two rules came out of it, and with them 4,489:

* **Op `85 hh` on the target-list track sets every target's heading** (C1/627A; leg 158 f14564): the hit's shudder lifts
  the three PCs together. `field-picture-party-shudder-heading-is-the-whole-lists`.
* **OBJ priority 0 / 1 is behind the arena's BG1 / BG2 pixels, low-priority tiles too** (mode 1's order; leg 159
  f65310-f65407, the second call of the bits): the two enemies are not on the picture until the discs open.
  `field-picture-core-revive-enemies-behind-bg1`.

What the other samples are, by class:

* **A load's end** (legs 142 f23400, 144 f34200-f35100, 147 f16800-f17700, 156 f38100): the port ends a location load
  some frames before the cartridge (leg 147's entry into 135: the ramp from f16671 against f16705), walks from there on
  the pad's own frames and meets the cartridge's place again at the next stop. The length of an NMI-off load is the
  timing class; the tape holds most loads' ends and not these.
* **A scroll's phase after such a load** (leg 156 f38700, the Epoch's cockpit: the sea under it, 8661 px at every
  offset): the layer moves a step a frame from the load's end, so its phase is the load's.
* **A dissolve's packets** (10-16 px on a sample in legs 138, 139, 141, 143, 146, 147, 150, 151: a type-2 corpse, two
  packets a level) -- FIXED: the cells' tiles are where their OAM names put them, so for a type 2 outside combatant 3
  cells 4-7's bottom halves are in the level's second packet (battle_enemy_cells.md; leg 143 f12598 / f12600: 9 / 10 px
  -> 0). `field-picture-corpse-packets-follow-the-cells-names`.
* **The PPU's line limits in a fight** (legs 139 f2700 / f23100, 145 f35700, 153 f16200: 4-53 px) -- FIXED: a line with
  more than 34 OBJ slivers loses the front entries' (two Synchrites and a smoke over Magus: 36 on lines 50-61, the
  front enemy's first cell gone). The painter lists its entries in a first walk and plots the slivers the rule keeps
  (battle_enemy_cells.md). `field-picture-fight-obj-line-limit-drops-the-front-slivers`.
* **The effect layer's sub-screen backdrop** (leg 150 f6000 / f7500, Spekkio's sweep: 163 / 82 px) -- FIXED: the
  arena's coverage under the view is read at the row's own battle scroll (battle_effect_orbit.md).
  `field-picture-effect-sub-backdrop-follows-the-arena-rows`.
* **An orbit's depth** (leg 150 f27600, a flame round Magus: 13 px) -- FIXED: mover mode 5's matrix byte is the
  compose's on the same picture. `field-picture-orbit-depth-is-the-movers-on-its-own-picture`.
* **The iris's bare rim** (leg 160 f10800: 82 px at port -2; the first audit's legs 11 f3300 and 12 f2100, "the Gate's
  window edge") -- FIXED: inside the window the backdrop is out of the colour math (field_iris_window.md sec. 11).
  `field-picture-iris-backdrop-is-out-of-the-colour-math`.
* **The Tech screen** (legs 141 f50100, 143 f55500, 155 f28800: 16-107 px) -- FIXED, two rules: HDMA channel 2's TM
  record FF/BBDA has no OBJ on lines 1-16, so the caster's cast pose loses its top rows (menu2_tech_screen.md;
  `field-picture-tech-screen-lines-without-obj`), and the caster panel keeps the HP C2/BA2F drew while the heal's number
  rises (`field-picture-tech-caster-panel-keeps-its-drawn-hp`).
* **A felled PC's pose** (leg 154 f24300-f26400: 17-531 px) -- FIXED: the fallen pose D1:5F42 is the action close's
  (C1/414E-41AC, its only readers), not the HP write's (C1/ECDB-ED15 sets the dead flag alone).
  `field-picture-fallen-pose-is-the-action-closes`.
* **Leg 144 f41700** (63 px at port -3, a carpet's edge a colour step apart): the load-end class. The colour page
  `$7E:2200` is the cartridge's on the same frame at every frame of f41690-f41704 (WRAM), and the room has no colour
  math (`--hdma`: CGADSUB 00); the picture's best fit is a frame further than the field's usual -2 because the leg runs
  on from its early load end (f34200-f35100 above), so the palette's 4-frame step is met a frame apart.
* **Leg 151 f13200** (78 px): 0 px on the commit of the rules above (not traced to one of them).
* **Leg 159 f113400-f114300** (the fair after the fall, 102-1003 px at port -2: NPCs on other paths) -- the battle
  exit's timing class (CLAUDE.md, the 2026-11-07 decision). Loc 1DF's object 0 runs `D8 93 E0` (the Core's fight) at
  0x002C, then `48 EC 01 7F 06` (the outcome `$7F01EC` to local 6), an IF, and `CHANGELOC 52` (its pointer counted
  from the script's start, the 0x160-byte function table included: `$1180` 018F = 0x002F). The fight hands back on
  f104692 in the port and on f104693 on the cartridge (the exit's release on the SPC fade lattice); every later
  difference follows from that frame: the fade a frame ahead (`$0118`-`$011D`), loc 052 committed on f104973 for the
  cartridge's f104974, the play clock `$0400` a tick behind from there (the load frame's), C0/0C70's `$01F8` seeded
  from it (43 for 42 on the 050 load), and the fair's NPC rolls with it. Measured with s233_frame_cells_cut (the
  objects' `$1180`, `$0100`-`$011F`, `$0400`, `$01F8` over f0-f113720): before f104692 the two sides differ only on the
  frame a load writes the cursor (f2899, f39937: the cartridge's store a frame before the port's, equal on the next),
  and between the hand-back and the commit only in the fade's countdown.

## The pictures inside legs 0-137 (2026-11-28, the audit)

Every leg 0-137 on the cartridge's clock (`PA_CLOCK=1`), the cartridge's picture every 300 frames against the port's
frames -6..+6 around it (scratch `s254_picaudit_range.py` -> `s17_picaudit.py`; the port on 515e4b4's code): 11,412
samples in 138 legs, 26 legs with a sample apart. The harness first: the audit seeded the port with `--scene` even for
leg 00 (the route's port starts from its own power-on, `--boot`) -- with `--boot` its 8 samples are 0 px -- and without
`CT_SEED_VRAM` (port_timeline's; it moved none of the samples below). Classified:

* **Port bugs, fixed:**
  - Leg 65 f300 (342 px): a fight's boot drew the field's last OAM with the sprites under BG3's priority tiles mixed
    twice (field_bg3_wave_and_obj_under_bg.md sec. 3, "A fight's boot"). Leg 49 f1800 (2461 px on 515e4b4) is 0 px on the build with both fixes.
  - Leg 116 f18000 (251 px): the menu's tech list left out the dim next tech `$7F01E0`'s bit grants past FF/F951's cap
    (menu2_tech_screen.md, "The gate past the cap").
* **The seed, not the game:** leg 127 (57 samples, 532-20660 px) starts inside the Golem Boss fight leg 126 began; legs
  126 + 127 played as one pad from 126's state are 0 px at f2632 (127's f1500).
* **Timing (the classes closed before):**
  - The load clock (closed 2026-10-13): leg 62 f9300 / f9600 / f13500 (the braziers: the tile animation's `$051D` a run
    behind from loc 008's load at f8169, f8187 on), leg 82 f2100 (the torches: `$051D` a step behind from the X menu's
    return, f559 -- the IRQ of the resume frame steps before the main loop's `$0153` flip on the cartridge, after it in
    the port), legs 33 f21300 and 54 f300 (the first frame of a load's ramp).
  - The battle exit (closed 2026-11-07): leg 137 (f24000 / f24300 / f35400 / f60000-): Death Peak's snow a frame ahead.
    Loc 0F6's BG3 phases `$1D95` / `$1D98` and the wave's `$1DFB` are the cartridge's to f20939; the Lavos Spawn's fight
    hands back on f23749 and from there the port's phases are a frame ahead (09 / 08, 0C / 0A on f23750), the snow
    climbing two pixels a frame.
  - The SPC / C7 pace (closed 2026-11-07): leg 89 f2100 (19259 px). Loc 0A5's castle scene: object 13's `C1 02` (C0/35B5)
    takes the closed box on f359 on both sides and its next op `EA 48` (C0/3C2F, `$29AE` = 48 by C0/3C39) parks the main
    loop for the song's upload, f360-f378 (the SPC's port reads ~1300 a frame); the port's field resumes a frame off, and
    the scene's four relative `E6` layer drifts (`E6 00 F8 07 C0` x3, `E6 00 F8 07 80`, `E6 00 00 07 C0`) each start a
    frame apart, so the castle stands a few pixels elsewhere until the drift back (f2200 0 px).
* **Port bugs, fixed (the second pass, 2026-11-28):**
  - Leg 104 f91500 (the 65,000,000 B.C. sky darkening over the world): the world objects' far calls C6/E072 (the
    dark-sky ramp on the fixed colour, HDMA channel 1 on COLDATA) and C6/E568 (the ramp's step) were underived and
    skipped (world.c CtWorldObjOp4E). Check field-picture-world-dark-sky-ramp-on-coldata-vs-cartridge.
  - Leg 122 f79200 / f79500 (Lavos's fall: the falling rocks): C6/E694 (a rock's random place from the C0/FE00 table at
    `$1B30`) and C6/E77F (its 32-bit velocity step). Check field-picture-world-falling-rocks-native-places-and-steps-vs-cartridge.
  - Leg 114 f68700 (Mt. Woe's summit after Giga Gaia, 8594 px): the field's TM / TS are HDMA channel 4's `$7F:1520` /
    `$1521`, not the shadows `$0BD7` / `$0BD8` a fight's return re-decodes. Check
    field-picture-field-screens-are-channel-4s-not-the-shadow-vs-cartridge.
  - Leg 114 f70800 (the 12000 B.C. world's blizzard, 12727 px): C6/E2B5 steps the BG3 camera `$24` / `$2A`; the port's
    native wrote the words but the picture drew the camera copy (CtWorldCam bg3h / bg3v), which op 4E now hands the far
    target and takes back. Check field-picture-world-far-call-steps-the-bg3-camera-vs-cartridge.
  - Leg 119 f16200-f20700 (the Geno Dome's elevator, 1110 px): a map-built BG2 taller than 16 metatiles is a 32x64
    tilemap (C0/79AE, `$1D85` = 2, BG2SC `$6A`): its second half is below, not to the right
    (field_bg_tilemap.md sec. 7.6). Check field-ring-tall-tilemap-vs-cartridge.
  - Leg 104 f91200 (1411 px: the dactyl that carries Crono in another pose): the party ops of the party family
    (CtVmPartyGateFamily) write a PC's move mode `$1100,X` (obj 6 on f89037, 01 -> 03), and the port's conga kept its
    own copy (`sc->mode[]`): the PC that left the party ran a follower arm and walked another pose. The family's writes
    of `$1100,X` are the conga's mode now. Check field-picture-party-leaver-is-no-follower-vs-cartridge.
  - Leg 114 f65985-f66005 (6114 px: Haste's description strip in the port only): CD/04DF, the top box's typewriter
    step, is called by CD/3E89 (the tail of CD/3E75's wait) AND by CD/04DB (CD/04AA's end); a corpse's death routine
    CD/0043 runs `JSR CD/3E75 / JSL CD04AA` on its `$CCEA` wait (D0046) and D00FB `JSL CD04AA` after each dissolve
    level, so the box types two characters a frame there (measured with `--lifetrace`, f65749-f65793). battle.c steps
    the box a second time on those frames. Check field-picture-dissolve-types-twice-a-frame-vs-cartridge. (The boss
    death loop CD/0E05 has the same `JSR CD/3E75 / JSL CD04AA` pair; not measured.)
  - Leg 107 f9832-f9904 (25 px: a mutant's eye shut on the cartridge): an enemy's sprite shows the tiles VRAM holds
    under its OAM names, and only the NMI ships the gathered tiles there (CF/E3F8 one group a call on `$A4`, CF/E481 the
    combatant `$9679`); the fight's boot ships no enemy's, the entrance ladder keeps `$A4` at 0, so to the walks' first
    uploads (f9904) cmb 7's tiles 6 / 29 are what the field left. field.c draws the enemies (types 0-2) from the fight's
    OBJ VRAM image (the field's at C0/0918's save, the uploads write the shipped poses' gathers, a dissolve's last level
    blanks its region, the return gives the written words back). Check field-picture-enemy-tiles-are-vrams-vs-cartridge.
  - Leg 114 f63096 (3116 px: Giga Gaia's hands drawn as they came back): the draw list CF/E83F gates a combatant on
    `$96F5 + cmb` as the compose read it -- the previous main loop's byte, shipped by the next NMI: `$96F5` 7 / 9 rise
    on f63095, the hands' cells are at y 240 in OAM through f63096 and at their feet from f63097. battle.c presCmp,
    fight_figures.c battleObjOrder. Check field-picture-presence-is-the-composes-vs-cartridge.
  - Leg 104 f55303-f55342 (729 px falling to 17: Azala's death dissolve in another pose): the death routine dithers the
    corpse's own mirror (CD/010A) and ships it, and the compose lays it out from `$9907`; `$9907` is the same on both
    sides there, and the port dissolved the pose it latched at the death (idleDeathPose). With the fight's OBJ VRAM image
    the corpse is the image's tiles in `$9907`'s layout. Check field-picture-corpse-is-its-vram-vs-cartridge.
  - Leg 104 f91568-f91708 (309-31745 px: Lavos's impact over 65,000,000 B.C., a white disc growing over the hill):
    op 34's C2/7957 (channel 2 = DMAP 41 on WH2 / WH3 from $7E:8A42, as C6/E470) and C2/7981 (a frame: C3/0008's circle,
    `LDA #01`, round the object's +14 / +18, radius +22, into $9176 / $9416 by +24's parity) were underived; from
    f91654 window 2 masks BG1 / BG2 on the main screen (`$38` = 88, TMW `$43` = 13) and the disc is CGRAM 0's white
    with the fires over it, which the world's window pass (window 1 only) did not draw. world.c, field.c
    worldComposeAt. Checks field-picture-world-window-two-circle-vs-cartridge and
    field-picture-world-window-two-masks-the-map-vs-cartridge.
  - Leg 114 f63100 (828 px, Giga Gaia's left hand a line low): a script's teleport (ops 19 / 1A / 1B, C1/561F) is the
    main loop's, after the frame's NMI movers, so the compose's copy keeps the foot the movers left -- on f63099 CF/F07C
    writes `$1D2C` A0 -> 9F and C1:564D (the target-list arm, track 4: every `$A018,Y`) 78; OAM has the hand at 111. The
    port kept the frame's start (A0), and its ops 1A / 1B on track 4 wrote `ascRole[4]` alone. battle.c
    battleAscTeleportList, battleAscFootMark. Check field-picture-teleport-keeps-the-movers-foot-vs-cartridge.
  - Legs 102 f12300, 100 f69300 / f117300, 114 f28800, 116 f68700 (544-581 px: a live enemy missing after another's
    death): a corpse's dissolve ships its whole region (CE:F17C[cmb], CE:F156[type]) but CD/010A dithered only its own
    tiles; leg 102's cmb 3 region (words $0400-$05FF) holds cmb 4's tiles from $0480, and the image blanked them with
    the corpse's. Check field-picture-dissolve-keeps-the-neighbours-tiles-vs-cartridge.
  - Leg 92 f73800 (616 px, the Flea's Magic): the Flea's last pose (04) is published on the frame the action's last
    track ends; `$A012`'s two steps (the compose's CF/E764 DEC, the NMI's CF/E481 upload of the combatant `$9679`) are
    every frame's, but the port ran them inside the interpreter's pose tick, which stops with the action: the new pose's
    OAM over the old pose's tiles. battle.c battleAscPmBlockService, run by battleUploadService while the interpreter is
    off. Check field-picture-last-pose-ships-after-the-script-vs-cartridge.
  - Leg 154 f35100 (82 px at every lag, the Black Omen's shop): the list's scrollbar arrows blinked in the opposite
    phase. C2/D6AD `STZ $0D97`, in the sell quantity window's tail only (the buy's has none), restarts the blink; the
    port never wrote it. menu.c, the shop's sub-states 4 / 5. Check
    field-picture-shop-sale-restarts-the-scrollbar-blink-vs-cartridge. 65 f63000, 116 f106200, 159 f84300: 0 px now.
  - **144 f41700 (63 px, one colour a 5-bit step apart): the fight's entry a frame early, as its f34200.** The fade's
    accumulators (`$0920+EC/EE`, `+16C/16E`) run the cartridge's sequence one step ahead from f41673 (B8 B6 B4 .. against
    B6 B4 B2 ..); the leg is 0 px again by f42000.
  - **156 f38700 (8661 px, the Epoch over the sea, "Full speed ahead!"): the load's clock, after f38100's load.** The
    picture is 0 px at port +6 (the leg's lag is -1): the same frame seven frames later, the window and the Epoch
    matching at every lag and the sea's scroll only at +6.
  - **121 f27300-f47100 (4 px, a 2x2 block at (127, 52)): the fight's pace, carried by a palette cycle.** CGRAM 56-59
    (the live page `$2270`) cycle in 8-frame steps (period 96, a 32-frame hold); both sides step on the same frames, the
    index is the cartridge's to f23404, where the port's fight begins and the cartridge's field still runs. The cycle
    stands through the fight and resumes from its index, so the fight's length on each side (the class of f24600-f26700)
    leaves the port one step ahead to the leg's end.
* **The audit of 2026-12-01** (build 0bcdae9 = the dissolve, last-pose and shop-blink fixes, every leg on the
  cartridge's clock, a sample every 300 frames; build/_pt77/audit_ra): 140 of 162 legs at 0 px on every sample (122 on
  2026-11-30). The 22 others are the timing classes above (33 54 142 144 147 156 load ramps / ends and the load's clock,
  62 82 the load clock, 60 89 125 the SPC's pace, 95 the vortex, 121 134 137 159 the fight's pace and exit, 127 the seed,
  47b the clock's tape), leg 63 (fixed after the build: 6664dc1), and three open: 40, 85, 91.
* **The audit of 2026-11-30** (build b86e78d + the dissolve fix, every leg on the cartridge's clock, a sample every
  300 frames; build/_pt77/audit_qw_summary.txt): 122 of 162 legs at 0 px on every sample. The 40 others: the classes
  above (load ramps / ends 33 / 54 / 142 / 144 / 147 / 156, the load clock 62 / 82, the SPC pace 60 / 89 / 95 / 125, the
  fight's pace and exit 121 / 134 / 137 / 159, the seed 127, the vortex 95, the open 40 / 63 / 85 / 91) and isolated
  samples still to triage: 25 f2100, 53 f4200, 62 f14100, 65 f63000, 92 f73800 / f114900 (the Flea white on the
  cartridge), 94 f20700, 116 f105900 / f106200, 118 f22800 / f23100 / f44700, 121 f1500, 138 f9900, 142 f4500, 143
  f35400, 144 f41700, 149 f27900 / f28200, 151 f33900, 152 f11400, 153 f33000, 154 f35100, 155 f18300, 156 f38700, 159
  f84300, 47b f3000-f3900.
  - **47b f2860-f3900: the clock's tape, not the port.** On the port's own sound processor the run-out is 0 px at port -1
    on every sample f2800-f4200 (and the leg's check SAME); only with the cartridge's APU tape (`PA_CLOCK=1`) does it
    leave from f2860 (no offset in -30..+30 matches; the speed reads 18 / 17): the run-out counts the lead `$B2` down
    while no song's post is open, so a post the tape lands at the cartridge's frame moves the race's state. A harness
    artefact of the clock mode. 25 f2100 and 53 f4200: 0 px on the build with the dissolve fix.
  - **62 f14040-f14160 (Leene Square, 44-794 px): the load clock, as its braziers (f13500).** The party is 0 px at port
    -2 on every frame; what differs is the square's flags (the BG tile animation), a phase apart on the frames they turn
    (f14104: 68 px, the tent's flag only; f14105: 0 px). The sweep's best lag flips to -1 where the flags' difference is
    the larger. 94 f20700, 121 f1500, 138 f9900, 142 f4500, 143 f35400, 149 f27900: 0 px at their lag now.
* **Timing, the second pass:**
  - The SPC / C7 pace: leg 60 f5865-f6040 (143-258 px every 40 frames: the tower's four light pillars a tile step off).
    Song `$37` (`$1E00` = 10 37 on f5379) parks the main loop f5379-f5396 (`$0153` bit 0 held at 01) while the field
    IRQ runs the animated tiles every frame; where the upload ends against that IRQ decides `$051D`'s parity (FD/E022
    runs records 0-5 on even counts, 6-11 on odd), and the port's count is one behind from f5397 -- every record steps
    two frames off the cartridge's for the rest of the leg.
  - Leg 54 f26700: 0 px at port -2 / -3 (the alignment, no difference).
  - Leg 95 f83990-f84900 (entry 5, the vortex after Magus): the flames and candles a tile step off are the SPC / C7
    pace as leg 60's (song 10 parks the main loop f83718-f83745, `$051D` one behind from the resume on f83746); the
    BG2 squares (448 px on some frames, 10000-20000 on others) are the warp's passes, `$7441`'s endless main loop,
    whose pace is the CPU's speed (sequence_table.md sec. 17: ~2.7 frames a pass on the cartridge, one a frame in the
    port under the rule; the stage's logic, RNG and records graded equal by magus-vortex-entry5-stage-logic-vs-oracle).
  - The battle exit: leg 104 f89008 / f89032 (object 6's spawn after the fight, a frame off: the exit's release on the
    SPC fade lattice). Leg 104 f89520 / f89540: full-screen load frames (the load clock, closed 2026-10-13).
  - The SPC / C7 pace: leg 125 f184200 (18 px, the terminal's arrow): the cartridge's CGRAM colour 77 steps every 8
    frames (the PPU's CGRAM read after every frame, a scratch probe of `--peek`), but op EA asks for song `$19` on f184092 (`$1E00` = 10, C0/3C3C / 3C41) and the upload
    parks the main loop to f184097: one step lasts 13 frames there, and the cycle stands 4 frames off the port's after it.
  - The battle exit: leg 121 after its fight (a colour record a step ahead from f26723).
  - The fight's pace (as leg 35): leg 121 inside its fight, leg 134 f16500- (the combatants' poses).
* **Leg 91 FIXED 2026-12-01** (the afterimage, battle_afterimage.md "RESOLVED"): the draw reads the history after its
  frame's record (CF/E756 before CF/E778 in one IRQ chain); the port published the points before the next tick's
  record. f69876-f69961 every frame: 86 of 86 at 0 px (11 of 78 before); the attract's Ice Sword trail c7490-c7545 all
  identical (two frames 278-372 px before).
* **The shifted audit of 2026-12-01** (build/_pt77/audit_rc150: the samples 150 frames off the first audit's, every leg
  on the cartridge's clock). New against the first: legs 92 f150, 107 f4050, 117 f18450 and isolated samples in 125 and
  159; the rest in the classes above.
  - **Leg 117 FIXED** (f18441-f18496, 676 px, the statue in Kajar dim on a fight's boot): the boot's pictures drew the
    field's last sprites with a copy of the CGRAM taken at the entry, where every NMI ships the page (the field's on
    the two frames before the fight's NMI, then CD/08B4); and the boot's staging D1/F2DD-F2F6 switches off the field's
    palette records on the OBJ palettes (`STZ $0520,X` when `$0521,X` is negative, unless `$2A21` bit 1), which the
    port did not -- a field fade on the statue's palette 2 ran on into the fight. f18430-f18511 every frame: 82 of 82
    at 0 px. `field-picture-boot-sprites-take-the-shipped-cgram-vs-cartridge`.
  - **Leg 92 f0-f150, the seed, not the game** (3217 px on f5 down to 4 px on f150: the lamps' halos in loc 0A9, a sub
    screen layer added by the colour math, are not on the port's pictures from the leg's seed). Legs 91 + 92 played as
    one pad from 91's start: 92's f5 (f92178) is 0 px at port -2. Leg 91's own last pictures (f92150-f92163) are 0 px
    too; the cartridge shows no halo there yet (f92150: the plain picture is BG1 + the fixed colour).
  - **Leg 125 f750 FIXED** (Byte's fight in the Blackbird, f660-f764 1-361 px: a smoke cloud's lower rows under the
    floor): an effect object's cells carry their own attribute's priority (CF/EF66 `($4503 & CF) | $AB5F`, here 3 --
    in front of BG1's priority tiles); the port's combatant pass marked them with the cells' priority. f600-f988: 98 of
    98 at 0 px. `field-picture-fx-object-keeps-its-own-priority-vs-cartridge`.
  - **Leg 159 f82350 FIXED** (24 px, the Core's fight: an enemy's afterimage copies over the white object of another
    entry): the copies are the LAST OAM of the combatant's own Y-sorted entry (CF/E906 the shadow, CF/E909 -> CF/E92C
    the copies) -- for a front combatant that entry is not the FE entry at the list's head that drew its cells. On the
    cartridge: the front enemy's body at OAM 4-7, three other entries at 8-19, its copies at 20-35. The port drew the
    copies with the cells. `field-picture-afterimage-is-its-own-entrys-last-oam-vs-cartridge`. Leg 159 f40350 is 0 px
    at port -2 / -1 on the current build.
  - **Leg 159 f53550 FIXED** (45 px, the target hand's top a step bluer over an enemy): the sprites drawn after the
    combatants (the cloud, the bracket, the hand) did not mark their OBJ priority, so the hand's pixels kept the enemy's
    0 (attribute 08) and the effect layer's BG3 pass added BG3 to them. f53530-f53560: 16 of 16 at 0 px.
    `field-picture-hand-keeps-its-own-priority-vs-cartridge`.
  - **Leg 125 f92237-f92252 FIXED** (286-290 px, the robot on the wing shown 16 frames early after a fight): not a
    priority -- its tiles. The fight's boot zeroes the whole OBJ mirror (CF/FB92-FB9C, `STZ $2D00,X` over
    $7E:2D01-$ACEC, CF:FB9A on f90647) and CF/E3F8 ships its runs WHOLE: group 2's run B ($72AD -> VRAM words
    $0780-$09FF) carried the zeroed slots of combatants 7-8 (a fight of two enemies) over the robot's tiles 88-9F every
    8 frames (CF:E479, from f90734). Back in the field the robot's OAM 28-31 names blank tiles until the field drain
    uploads its next frame (C0/CC78 -> C0/B1B2, the NMI before f92253). The port's fight image wrote only the gathered
    tiles. (The earlier "isolated OBJ layer has its pixels" was s295's own off-by-one: PEEK_ISOBG renders a frame more
    than the plain dump.) Derived by a workflow (two RE agents, three skeptics each). f92226-f92252: 14 of 14 at 0 px.
    `field-picture-fight-ships-whole-runs-of-the-zeroed-mirror-vs-cartridge`. Not done: the PC seats' group 0 and a
    staged type-3 combatant's runs (their mirror writers are not modelled; those words are left as they were).
  - **Leg 107 FIXED** (f4043 / f4050 / f4057, 247-322 px, the lead's walk a step of animation off in loc 0E3): the
    lead's loop (ops 12 / 11) ends on its B0 in the frame the d-pad starts the walk; the cartridge's B0 visit runs
    C0/9E84 (3002 -> 3040 -> 9E29) and the walk's animation starts that frame (`$1682` 01, `$1603` 07 on f4041). The
    port's host keeps its 9E84 only for a lead already on the B0, so the walk began a frame later. ct_vm.c
    CtSceneLeadAnimPend. f4030-f4101: 72 of 72 at 0 px. `field-picture-lead-b0-visit-selects-the-walk-vs-cartridge`.
* **The second shifted audit of 2026-12-02** (build/_pt77/audit_rd75: samples at 75 + 150k, every leg on the
  cartridge's clock, build ec6cdea).
  - **Leg 107 f3975-f3995 FIXED** (353 px, Crono turned right inside the gate's swirl, loc 0E3): the pilot's diagonal
    f3968-f3979 publishes the intent 10F0 (C0/881E, `$011F` = 01) while the lead runs ops 11 / 12 at priority 7 -- no
    B0 visit (`$1A03`, C0/3040's store, unwritten f3955-f3996), so no C0/9E84 and `$1602` stays 01. The port's host
    took its own 9E84's facing whenever the lead moved. field.c leadRan9E84. f3950-f4100: 31 of 31 at 0 px.
    `field-picture-lead-keeps-facing-off-its-b0-vs-cartridge`.
  - The rest of the audit went to a triage workflow (an RE agent a leg, a skeptic a finding) and a second pass by hand.
    FIXED in one batch (each sample 0 px at its leg's lag on the fixed build):
    - **Legs 100 f105673-f105675 and 93 f88275** (332 px, the lead's walk kept / 48 px, the Roly's tiles at the fight's
      boot): the `$0117` bit-5 align loop C0/1781 (`JSR 885A / JSR 00BF`) runs the event pass with no C0/881E, so the
      lead's B0 visit on its last frame reads the intent the last 881E left (`$1D2C/$1D2D` = 00 F0 until C0/8831 on the
      RESUME frame) and keeps the walk; the port's B0 arm zeroed it as 881E would. Leg 93: the stand a frame early moved
      the anim drain's budget, and the Roly's tiles were shipped before the boot froze the field's VRAM. ct_vm.c
      g_vmBodyLeg. `field-picture-align-frame-keeps-the-intent-vs-cartridge`.
    - **Legs 143 f51225 and 138 f66494 / f66525** (154 / 229 px, an effect strand a pixel off for one picture): the IRQ
      chain's links (CF/ECC2) run before the main loop's script teleport (C1/5652-5664), so an object linked to the
      teleported one through bit 6 keeps the pre-teleport point that frame, in the compose and in WRAM (`$A242 = 8F by
      CF/ECFF`, then `$A240 = 90 by C1/565C`). battle.c, after the track loop.
    - **Leg 116 f119156-f119181** (156-414 px, the target hands and the bracket lavender instead of white): CF/E6AA-E6D3
      rewrites OAM entries 0-3's attribute every service pass (`AND #F1 / ORA $9F46`); op C9's `$9F46` bit 3 puts them on
      palette 5, and a hand the main loop rebuilt (C1/1992's 32) shows palette 1 for one picture of four. battle.c's
      bank-CF pass; the hand's attribute (battle.h handOam.attr) drawn by fight_figures.c battleTargetCursorRender.
    - **Legs 156 f41924-f41937, 144 f46468-f46481, 142 f33675** (5101-7016 px, a menu's entry fade): the field's NMI
      ships the live page `$7E:2200` under C0/0CCE's / C0/1949's fade loop, so the colour records' steps reach the
      picture; the port scaled the frame the open froze. field.c fieldEntry: the fade's frames 1-15 are the field's own
      frame (as the resume's fieldResume), the objects standing. `field-picture-entry-fade-shows-the-live-page-vs-cartridge`.
    - **Leg 144 f34135 on** (the Tech list, then 7514-26675 px and a 34-frame shift to the leg's end -- the f34200-f35325,
      f41700, f46425 / f47025 samples the earlier audits filed under the load clock): Down on the last of Marle's eight
      techs wraps to the first (C2/BB66-BB70 `$0DDB` 0, a page of 8 -> `$57` 0; C2/B70A `JSR C2/EA53`), and the route's
      A opens Aura's target; the port clamped, so its B presses closed the menu one press early. field.c, the Tech list.
      `field-picture-tech-list-wraps-with-no-scroll-vs-cartridge`.
    - **Leg 106 f11603-f11651** (349-417 px, Crono facing up instead of right): the diagonal arm C0/A108 keeps the facing
      when it is 00 or 03 and stores 03 otherwise, reading the lead's own `$1602` (01, a script's); the host seeded it
      from its stale mirror (00). field.c, the lead controller. `field-picture-diagonal-starts-from-the-leads-own-facing-vs-cartridge`.
    - **Leg 157 f8888-f8934 and f21222-f21260** (three fight bugs): CF/FCC9 `STA $0900` puts OAM entries 0-3 (the bracket
      or the hand) off screen at the module's exit (156 px); CF/FE20's stores for a corpse with no routine come from
      C1/881C, after the counter's whole action, not at its decode (the select vetoed, 404 px); C1/356D's `JSL CD0009`
      types one more glyph on the victory's frame (27 px). `field-picture-exit-puts-the-bracket-off-screen-vs-cartridge`,
      `-death-scan-after-the-counters-action-`, `-victory-stager-types-a-glyph-`.
    - **Legs 157 f8930 / f21249 / f21257 and 137 f55575** (the fights' exit tails: the water a scroll step ahead of its
      palette, 31295 px; the snow's cycling colours, 202 px): D1/F4C0 stores `$2C70..$2C7B` into the scroll registers
      (F4F5-F545) before its drift (F549 `JSL CD/0C89`), so the tail's pictures show the counters as the last NMI left
      them; the port drew them after the drift. battle_nmi.c CtBattleTailFrame keeps those words (CtBattleArenaFillWords).
      f8915-f8936: 22 of 22 at 0 px.
    - **Leg 159 f64125** (33912 px, the Core's scene un-faded for one picture): CD/0453's CD/048F stages the arena's
      shadows after CD/048C's wait, so D1/E7AF copies them into the live records a frame later; the port's teardown step
      ran ahead of its NMI head and the copy came at once. battle_effects.c g_fxShadowStageDue.
      `field-picture-teardown-stages-the-shadows-after-its-wait-vs-cartridge`.
    - **Leg 122 f69967-f69986** (12512 px, Lavos's water a line off under a park): the window wave's BG3 sits on the
      camera the shown HDMA set holds (`$7F:150A`), as the crop does, not the live one a line on. field.c, the BG3 row
      wave. `field-picture-wave-bg3-on-the-shown-camera-vs-cartridge`.
    - **Leg 122 f72975** (256 px, a box band's last line): WOBJSEL 20 / CGWSEL 12 -- colour window 1 on channel 5's
      edges, math prevented outside -- is now modelled per pixel in drawCtWindowPpu (window 2 still falls back to the
      bitmap). `field-picture-box-band-takes-the-colour-window-vs-cartridge`.
    - Leg 142 f33675 (the shop's entry fade) and f42225 (a linked claw arc) are the entry-fade and the link classes
      above; 138 f66494 / f66525 too.
    - **Leg 57 f4815-f4915** (115 px, the decision hand; derived by a subagent): C0/F05E writes BG3 words 28FC-28FF
      (palette 2) at map $1C02 + $40·line, characters FC-FF at $57E0 from C0/6F5E's `$FF:9260` (the menu font's
      0x60-0x63); the hand's colours are CGRAM 9-11, which a fight's CC/E6B7 leaves at 1483 / 4A51 / 7FFF until the next
      load. The port drew a fixed oracle-lifted image in the load's colours (src/data/dlg_cursor.h, no longer used by
      the field); host_text.c drawChoiceBox draws the four cells. Leg 21 f160 stays 0 px.
      `field-picture-decision-hand-takes-the-text-palette-vs-cartridge`.
    - **Leg 159 f104175** (6851 px, BG2 on the sub screen unwaved, TM 11 TS 02 CGADSUB 01, FIXED 2026-12-03): the
      PPU scrolls BG2 by its own line records (the effect program's sines) whichever screen it is on. The port's
      "apart" mix took TM 13 only, and its BG2 sample was the compose with BG1/BG3 off -- under TM 11 the backdrop
      (a first try with it made the picture worse, 8274 px). Now BG2's own picture (CtFieldSceneBakeLayerAlone) is
      the sub pixel of BG1's main pixel, each at its own row delta; where BG1 is clear, BG2 (TM 13) or the backdrop
      with CGADSUB bit 5's math. `field-picture-sub-screen-bg2-takes-its-own-wave-vs-cartridge`.
  - **Leg 159, the Core's exit (f104670, FIXED; found by the workflow's skeptic)**: CD/0453 ends `CD/0497-04A1 /
    CD/04A2 JSR CD/3E75 / RTS`, and CD/0DE2's test and CD/040D's `$CA25` = 08 (the exit tail's install) come after
    that wait; the port's last-form exit (battle_exit.c battleExitLastForm, case 1/5) ran the test on the teardown's last
    frame, so the tail's NMI came a frame early: `$7C` stopped at 41 (odd) and the battle IRQ stepped `$051D` 11 times
    through the tail, the play clock a tick short -- the animated tiles' parity and the next rooms' `$01F8` rolls apart.
    Now `$CA25`, `$7C`, `$051D` and `$0400` are the cartridge's on every frame f104664-f104690
    (`leg-cells-core-exit-tail-after-the-teardowns-wait-vs-cartridge`, tools/leg_cells_cmp.py). The fair's samples
    f111750-f115425 stay apart from f107079: song `$48` (`$1E00` = 10 48 A8, f107056) parks the main loop and `$051D`
    leaves the park a count apart -- the SPC / C7 pace (TIMING, as legs 60 / 61).
  - ROM coverage (disasm/notes/rom_coverage.md, tools/rom_coverage.py): of the 2098 routines the cartridge calls along
    the playthrough, 301 are named nowhere in src/ (1.9% of the calls) -- the list to work through.
  - TIMING: legs 94 f41475 and 149 f41475 (220 / 82 px at -3, 0 px at -4: the lag, not the picture).
  - TIMING: leg 61 f14305 on (50 px, two torches a step apart): song `$0C` (`$1E00` = 10 0C B0, f14304) parks the main
    loop while the IRQ steps the tiles; `$051D` one behind from f14305 -- the SPC / C7 pace, as leg 60's. Leg 144 f41700
    and f42375 (skeptic-checked: seeded from the cartridge's f42300 the window is 0 px at -2).
* **The third shifted audit of 2026-12-03** (build/_pt77/audit_re25: samples at 25 + 150k, every leg on the cartridge's
  clock, build 68b249e + nothing). 31 legs with a sample apart; triaged with s17_picoff (lags -8..+4), frame sweeps and
  the oracle's lifetrace.
  - **Leg 17 f6110-f6210 FIXED** (97-103 px every other sample, Crono's head): Crono's function runs `AE` (f6022),
    `AA 17` (f6026, C0/2E67-2E77: `$1682` = 17, `$1782` = 01) and returns to his B0 (03A9 `00`, 039F `B0`) on f6090; the
    lead's B0 runs C0/3040 -> 9E29 -> 9E84, whose idle chain writes nothing with `$0158` = 8088 and `$011F` = 01 (A206-A210),
    so the nod holds to the leg's end. The port's RETURN arm (ct_vm.c, the stand-in for the followers' C0/3002 arms
    A26B / A2CE) zeroed the lead's anim and mode too. It now takes `$1100,X` = 1 / 2 only.
    `field-picture-lead-b0-keeps-the-scripts-animeset-vs-cartridge`. (field-scene8-crono-stands-after-fn8 re-pinned: its
    synthetic CT_CALLFN run calls a function with no `AE`; the real flow -- `AE` at 04B4 before the walk, measured on
    scene8_gate_cutscene.state -- is vmdiff-scene8-gate-cutscene's.)
  - **Leg 14 f1605-f1705 FIXED** (275-359 px, Crono a step ahead after a fight, the d-pad held): C0/0304's chain waits in
    `JSR C0/00EB` (C0/881E, C0/00DE, the NMI wait) and runs no main-loop leg and no event pass; C0/035B stores `$011F` on
    f1598, 00EB runs on f1598-f1599 and the runner C0/5A93 first on f1600 (9E84's walk there, C0/A181). The port's host
    controller walked the lead on the chain's last wait (f1599). field.c: mlHead / mlBody off while battleReturnHold > 0.
    `field-picture-battle-return-waits-run-no-main-loop-vs-cartridge`. Not modelled: C0/881E's intent bytes on those two
    waits (no reader before the next pass).
  - **Legs 47 / 47b f325-f334 FIXED** (3328 px, lines 211-223): op FF's ramp to the race's sequence (C0/3FC1 `DEC $19 /
    ... / JSR C0/EC60`, `$0119` 0F -> 00 over f321-f335) runs in the field's program, so the NMI re-arms the V-IRQ and
    C0/ECCC blanks line 211 on every ramp frame; the port stopped the blank as soon as the sequence was asked.
    `field-picture-ff-ramp-keeps-the-irq-blank-vs-cartridge`.
  - **Leg 44 f1516-f1532 FIXED** (23 px, the record's bottom-left bracket corner; derived by a subagent): the bracket's
    four corners spawn a trail clone a frame each (7F:0751 `09 D4 07 7F`); with the 60 child blocks full (f1514-f1516)
    C2/048A falls out with X past the table and C2/04D9 still stores pc / bank / wait at X - $40 = `$1AF0` (C2/04F0-04FA),
    restarting block 63's clone (its blink re-phased, alive to f1531). The port's op 09 wrote nothing. Also op 09's
    C2/04AA `STZ $0003,X` is 16-bit (+4 too). world.c op 09 / 43, CtWorldSpawnVm.
    `field-picture-world-full-spawn-restarts-the-last-block-vs-cartridge`. (Still unported: C2/054E's `INC $0003,X` for
    VM blocks -- the port counts `+3E` instead; only op 3A reads `+3`, not met on the route.)
  - TIMING / known classes: 121 (the fight's pace and the palette cycle), 125 f25 (seed), 125 f182275-f204175 (the
    escalator's tile phase after song `$19`'s park: f184075 5125 px static at every lag; the SPC / C7 pace) and its end,
    127 (seed), 134 f16375-f21025 (the fight's pace), 137 (fight pace and exit), 138 / 141 / 146 / 148 / 154 (82 px at -3,
    0 px at -4: the lag), 156 (load ramps), 159 f111925+ (song `$48`'s park), 54 / 92 f25 (seed), 60 / 89 (SPC pace),
    62 / 82 (load clock), 95 (the vortex), 40 (open, the tilemap column), 92 f31225 (the menu's play clock `TIME 05:04` /
    `05:05`: `$0400`, the battle exit's class).
  - **Leg 159 f68475-f68700, f74875-f75100, f80325-f80550 FIXED** (12000-22000 px every frame, the Core's effect;
    derived by a subagent): lines 0-160 TM 15 TS 02 with CGWSEL 00 / CGADSUB 81 / COLDATA C0 ($BE8D / $BE95): the colour
    math takes the FIXED colour (CGWSEL bit 1 clear), so the picture is BG1's green rays less 0 and BG2 (the room's Core,
    its records waving -2..2) is nowhere. CtComposeScene already dropped the sub screen there; CtFieldSceneScreenLayers
    reported the raw TS 02, and the arena's apart mix (field.c, widened to TM 1 by 1159ad3) subtracted BG2 at its wave on
    every waved line. scene.c now reports the sub screen the bake composes with. f68300-f81475 every 25 frames: 528 of 528
    at 0 px. `field-picture-sub-screen-unused-without-cgwsel-bit-1-vs-cartridge`.
  - **Leg 134 f40455-f40575 FIXED** (45-216 px, an object at the screen's right edge): obj 11's op 7F (C0/6D09) draws
    from the random cursor `$01F8` after the lead (obj 2) and the followers (objs 6, 7) roll it in their own visits
    (9E84's idle chain A22F-A233, `$0158` & 7F = 7F): BD / BE / BF, then C0, and its op 12 keeps it waiting; the port ran
    the followers' A26B / A2CE after the pass, obj 11 drew BE and walked off. ct_vm.c ctFolInline: the lead's push at the
    end of his visit and a follower's conga at the end of its own; C0/A810's integrate after the pass.
    `field-picture-followers-roll-in-their-own-visits-vs-cartridge` (the non-clock route check's leg 43 end picture moved
    49684 px @ +4 -> 50111 px @ +1, the leg still DIFFERENT there and SAME on the clock).
  - TIMING: leg 94 f41230-f41510 (57-65 px at every lag -10..-3, the torches): song `$40` (`$1E00` = 10 40 A0, f37715)
    parks the main loop to f37728 (`$0153` held at 00) and `$051D` leaves the park a count apart (6E / 6F from f37729
    to the leg's end) -- the SPC / C7 pace, as legs 60 / 61 / 159.
  - OPEN: 07 f1075 (197 px, the counter's emblem in the load's fade-in, one frame) and 57 f2275 (4 px, one frame).
* **The fourth shifted audit of 2026-12-04** (build/_pt77/audit_rf100: samples at 100 + 150k, every leg on the
  cartridge's clock, build 1cc9523). Triaged with s17_picoff, s300_oamcmp (the picture with OAM / WRAM side by side),
  frame sweeps, leg_window_cmp windows (s301 / s302) and the oracle's lifetrace.
  - **Leg 22 f1150 FIXED** (34 px, the right-hand nun in the fight's boot): TM 04 TS 13 -- OBJ on the sub screen
    alone -- and the Naga-ette parked under the nun (OAM 104 / 106, priority 0). On the sub screen BG1's carpet (its
    priority-0 tiles) beats an OBJ of priority 0, so the cell is the carpet; the battle compose's priority-0/1 cover pass
    tested the main screen's coverage. field.c objSubAlone: the sub screen's own levels (CtFieldSceneObjLevels).
    `field-picture-boot-obj-on-sub-alone-under-the-sub-bg-vs-cartridge`.
  - **Leg 85 f27397-f27442 FIXED** (43-621 px, Marle and Frog after the exchange): the respawn C0/597D-59D8 writes
    `$1180`, `$7F:0580-0900` and `$1C00` and nothing else, so the visit countdown `$1001,X` runs on: objects 2 and 4 run
    their fn0 tail on f27397, the frame after obj 0's `C8 00` resumes. CtSceneReinitObj reloaded the countdown. Derived
    with leg_window_cmp seeded at f27200 (a seed inside the black screen, f27370, does not hold).
    `field-picture-respawn-keeps-the-visit-countdown-vs-cartridge`. Seen, invisible: the exchange screen's scratch in
    `$1804` / `$1884` (C2/F49C, f27309-f27353, under the black; C0/0914 restores it) is not the port's.
  - **Leg 130 f19600-f20800 FIXED** (46-52 px, obj 13's sparkles one frame in 40; derived by a subagent): on f19518 the
    lead's fn4 loop sees loc[6] cleared and returns onto his B0, and that visit runs C0/3040 -> 9E29 -> 9E84 (its idle
    tail A211 zeroes `$1684` / `$1685` / `$1605`). The port's busy branch never armed the anim pend, so 9E84 was skipped,
    the lead's 5-frame animation a frame behind and the anim drain's two visits a pass (C0/CA76 / CAD9) reached obj 13 a
    frame early. field.c: CtSceneLeadAnimPend in the busy branch. f19400-f23060 every 20 frames: 184 of 184 at 0 px.
    `field-picture-busy-lead-back-on-b0-runs-9e84-vs-cartridge`.
  - **Leg 125 f67894-f67923 FIXED** (3378 px, the item window under the ribbon; derived by a subagent): the Blackbird
    confiscates the bag (`$0D7E` = FF); entering ITEM, C2/ADD0's C2/90FC stashes it and builds the list empty. The
    second B (f67892) leaves through C2/9A98 -> C2/9B71 -> ITEM's exit C2/ADC3, which only restores the bag (C2/9121),
    and the ribbon's own ITEM builder C2/AD50 skips the row builder C2/AE43 while `$0D7E` is set (C2/AD93): the window
    stays empty until Right (f67924). The port's ribbon preview drew the restored bag. menu.c mItemNoRows.
    `field-picture-confiscated-bag-item-preview-has-no-rows-vs-cartridge`.
  - **Leg 125 f67400 FIXED** (137 px, the menu's fade-in; found by a 20-frame sweep of the menu stretch, derived by a
    subagent): the party panel's ATK icon is C2/A216 -> C2/A1EF's `$0D4D` = (`$9A90` & 7) | 0x20 -- the character's id,
    written by string 0's code 07 (C2/F071); the weapon id is never read (the cartridge's map: 0021 Marle, 1022 Lucca with
    weapon 00). The port took the weapon record's icon byte: nothing with the weapons confiscated. And the detail's
    equipment rows (C2/A6F0 -> C2/F2DC) write each slot's name record as it is -- the empty ids 00 / 5A / 7B / 94 are all
    EF, blank; the port printed `7B`. menu.c mPanelAtkDefOne / mEquipCharPanel / mDetailRight.
    `field-picture-panel-icon-is-the-characters-vs-cartridge`. f67300-f68080 every 20 frames with the item-row fix: 39 of 40 at 0
    px, the 40th this frame, 0 px with this fix.
  - **Leg 07 f1075-f1076 FIXED** (197 px, the third audit's OPEN item; the fountain on loc 005, not the counter's
    emblem; derived by a subagent): the menu's reload C0/01A5 -> 01C3 C0/0960 (-> C0/6D2F) DMAs the location's characters
    to VRAM $2000 again, so the animated slots ($30C0 / $3290 / $3390 / $4600) hold the tileset's graphics (f1050) until
    their records step ($4500 on f1074, the rest on f1076: the fountain changes on f1077). The port's VRAM image was
    right; the scene's baked characters kept the pre-shop frame. field.c menu exit: the scene's characters from the image.
    `field-picture-menu-reload-resets-the-animated-tiles-vs-cartridge`.
  - **Leg 57 f2275 FIXED** (the third audit's "4 px" OPEN item was the best offset at the wrong alignment: 455 px at the
    fight's -1, the room's BG3 light; derived by a subagent): the effect teardown's CD/0497-04A1 (CD/0E23's colours 24-31)
    follow CD/0492-0494's wait and run after that frame's NMI (CF/E3C3's upload, then `$2234 = 44 by CD/0E2E`); the port
    ran them ahead of its NMI head. battle_effects.c g_fxTdTailDue, as CD/048F's g_fxShadowStageDue.
    `field-picture-teardown-tail-after-the-nmi-upload-vs-cartridge`.
  - TIMING / known classes, as the third audit's: 121, 125 f100 (seed) and f182350+ (the SPC / C7 pace), 127 (seed), 134
    and 137 (the fight's pace), 149 f41500 (the lag: 82 px at -3), 156 (load ramps), 159 f111850+ (song `$48`'s park), 40
    (open), 47b (the clock's tape), 54 / 92 f100 (seed), 60 / 89 (SPC pace), 62 / 82 (load clock), 94 f41350 (song `$40`'s
    park), 95 (the vortex).
* **The fifth shifted audit of 2026-12-04** (build/_pt77/audit_rg50: samples at 50 + 150k, every leg on the
  cartridge's clock, build 8b9919f). 165 legs; 145 at 0 px on every sample.
  - **Leg 138 f6500 FIXED** (5101 px, the flames in the End of Time's shop; derived by a subagent with PEEK_WRITEWATCH):
    the shop's entry fade C0/0CCE (`DEC $19 / JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60`) runs from the arm's own frame
    (`$0119` 0F -> 0E at f6499), and the colour records' mode-8 step FD/E4D8 writes colours 33-37 / 49-53 that frame;
    the NMI ships the page, so f6500's picture has them. The port computed fieldEntry before the arms set menuPhase = 1
    and drew the arm's frame as the frozen pre-open frame (the 7ddb20e edge-frame exception). field.c: the arm's frame
    joins fieldEntry after the arms. f6486-f6511 0 px at -2. `field-picture-entry-fade-first-frame-shows-the-live-page-vs-cartridge`.
  - **Legs 143 f23900 and 140 f52700 FIXED** (82 px, the Tech list's up arrow; derived by a subagent, the oracle's
    lifetrace): A on a usable tech runs C2/B466 `STZ $00D0` -- the menu's task runner (C2/81CA-8215) skips slot 4, the
    scrollbar task C2/8BB8 -- and B back to the list C2/B4BA `INC $D0` (a fresh start at C2/8BB8, `$0D9A` kept; the
    only stores to `$D0` in bank C2). `$0D96` / `$0D97` stand 01 / 00 from f23622 to f23850. The port stepped the task
    through the overlay, 228 steps: the 8/8 blink 4 frames early. field.c menuSbTask = 2 (held, still drawn).
    `field-picture-tech-target-parks-the-scrollbar-blink-vs-cartridge` (lag -2: a blink fits other lags too).
  - **Leg 114 f93350: the rule's cut, not the port** (19712 px, lines 134-210): the cartridge's shot of the frame the
    world load begins (loc 185 -> 1F5) has lines 134-210 byte-identical to f93349's -- the PPU drew lines 0-133 of that
    frame (forced blank) and the shot took the rest from the previous picture (the NMI-off rule's phase-0 start). The
    port's black frame is the frame's own picture; the fade-out before it is 0 px at -2.
  - TIMING / known classes, as the fourth audit's: 121, 125 f50 (seed) and f182450+ (the SPC / C7 pace), 127 (seed),
    134 and 137 (the fight's pace), 156 (load ramps), 159 f111950+ (song `$48`'s park), 40 (the seed: played on from leg
    39 it is 0 px since 2026-12-04, below), 47b (the clock's tape), 54 / 92 f50 (seed), 60 / 89 (SPC pace), 62 / 82 (load clock), 95 (the vortex).
* **The sixth shifted audit of 2026-12-05** (build/_pt77/audit_rh125: samples at 125 + 150k, every leg on the
  cartridge's clock, build 9474e87).
  - **Leg 104 f89525-f89542 FIXED** (53052 px, the whole screen red on the cartridge): op 0xF1 (C0/3D07) sets `$0121` =
    3F / `$0BE0` = 17 on f89490 and puts E0 / 00 back on f89506 (C0/3D6B-3D77) in the visit whose song command parks the
    main loop in C7/09E3 until f89543 (`--hookpc C000C7`: no visit f89505-89542; `$0153` stops flipping). FD/C2C1 builds no
    table set, so channel 6 keeps shipping set B's rows `$7F:152E` / `$152F` = 17 / 3F and the screen stays red to f89544.
    The park's length is the SPC / C7 class; what it shows is the picture. The port parked its runner too but drew the
    map's colour math from the live bytes. field.c fieldShippedMath: the shipped set's channel-6 map rows over the NMI's
    `E0` / `$0121`. `field-picture-park-keeps-the-shipped-colour-math-vs-cartridge`.
  - **Leg 92 f85775 FIXED** (1784 px, the Flea's orbit around Frog; derived by a subagent): the orbit service CF/F211 /
    CF/F21D writes the draw offsets `$A4AF` / `$A4A4` on row f85773 and op 2B (C1/587D: C1/588D / 5890 STZ) zeroes them in
    the main loop on f85774, after the compose (CF/E778): the cartridge's OAM keeps the f85773 offsets on pictures
    f85774-85775. battle.c: op 2B holds both offsets for the compose, as C4 / C5. `field-picture-offset-reset-after-the-compose-vs-cartridge`.
    Same class, not measured: the action wipe CC/F091 / F094 also stores both offsets from the main loop.
  - **Leg 54 f6268-f6284 FIXED** (124-855 px, the R-series' frames; derived by a subagent): field frames of loc 0E6. At
    f5941 the lead's fn5 ends its `AD 10`, `E3 01` sets `$011F` = 01 (C0/3C0D) and returns onto his B0; C0/3040 -> 9E29 ->
    9E84 runs on every such visit (gates `$0138` / `$1100` only), so its idle tail zeroes `$1686` / `$1687` / `$1607`
    (C0/A21F-A229) that frame. The port's host had read `$011F` = 00 (no 9E84, no pend) and the B0 gate re-read the live
    01: no run, the host's a frame later. The lead's 5-frame strip ran a frame behind, the anim FIFO (`$0176` / `$0177`,
    C0/C98A) queued him late, and the drain's two visits a pass (C0/CA76) served objects 0A / 0C a frame early.
    ct_vm.c: the B0 runs 9E84 unless the host ran it on the parked lead this frame (CtSceneLeadAnimRan); the intent's
    STZ (C0/882F) follows the gate the host's 881E read (CtSceneLeadHostLive). With no host (ct.exe --vmdiff) the old gate.
    `field-picture-one-lead-animation-a-visit-vs-cartridge`; f6262-6300 at -2: 39 of 39 at 0 px.
  - TIMING / known classes, as the fifth audit's: 95 (the vortex), 121, 125 f125 (seed) and f182375+ (SPC / C7), 127
    (seed), 134 and 137 (the fight's pace), 156 (load ramps), 159 f111725+ (song `$48`'s park: it begins between f111700
    and f111725), 94 f41375 (song `$40`'s park), 92 f125 (seed), 54 f125 / f275 (seed), 47b (the clock's tape), 62 / 82
    (load clock), 89 (SPC pace), 40 (seeded: a harness limit).
  - **Leg 158 f34773+ FIXED** (1 px, the exchange screen before the Lavos shell): Crono's new pose on f34773 has a pixel
    in colour 13 of his OBJ palette, CGRAM 9D = 7FFF on the cartridge -- his weapon's colour (D1:4B00 + 6 * CD:6CEC[0B]).
    The exchange (C2/C7AC) runs the Form's build C2/CAF3, whose C2/CB0A is `JSR C2/F5A7` (`$95BA`-`$95BF`, `$95DA`-`$95DF`
    by C2/F5DC on f34651 / f34683); the port loaded the weapon colours for screens 2 / 3 / 5 only and drew it black.
    field.c: screen 7 too. `field-picture-exchange-loads-the-weapon-colours-vs-cartridge`; f34768-34782 at -2: 15 of 15 at 0 px.
  - **Leg 130 f12275: the rule's cut, not the port** (19712 px): `$0119` ramps 0E -> 00 by C0/0C99 over f12260-f12274 and
    the load begins; the cartridge's shot keeps its non-black lines byte-identical to f12274's (the previous picture), as
    leg 114's f93350. f12200-12290 every 3 frames: 30 of 31 at 0 px, that one frame the only one.
* **The seventh shifted audit of 2026-12-05** (build/_pt77/audit_rh75: samples at 75 + 150k, every leg on the cartridge's
  clock, build 9faf486).
  - **Leg 113 f47025-f47035 FIXED** (50-140 px, `Got 1 Lapis!` before Algetty's shop): op C8 parks and C0/0C76 -> C0/0CCE
    fades with the main loop held (`--hookpc C000C7`: no visit f47022-f47036), so C0/1F87's typewriter stands at
    `Got 1 La`; the port's host typewriter (gated on mlBody) typed on through the fade. field.c: mlBody = 0 on fieldHeld
    frames (C0/0CCE, C0/1949, C0/2824). `field-picture-menu-entry-fade-stops-the-typewriter-vs-cartridge`; f47015-47035 at
    -2: 21 of 21 at 0 px.
    Reviewed against the listing (three readers, each claim re-derived): of the body only C0/881E is in C0/0CCE and
    C0/2824 (`$1F` zeroed; C0/1949 has none), so its `$01EB` = 80 and its controller stay on those frames (held881E), and
    the head C0/0097-00A4 runs on the entering iteration alone (mlHead = 0 on the loop's later frames: no Y flip C0/1916
    of `$0126` there). OPEN, read from the listing and not measured: C0/881E's `$0120` arm (C0/8A6D, a conveyor's
    momentum) with explore off runs in C0/0CCE / C0/2824 and the port's arm has `!fieldHeld`; the frame after C0/2824
    re-enters at C0/00A7 (op C8) or C0/00A4 (X / Y), with no pad latch or C0/18D9, and the port runs a whole iteration.
  - **Leg 119 f23013-f23037 FIXED** (112-150 px every 4th frame, Ice Sword's partners' hands): C1/180F stores attribute 32
    on OAM 0-2 (C1/1825-182D) at every rebuild; CF/E6AA's `ORA $9F46` (0A) turns them to palette 5 on the other frames, so
    they blink. The port's partners arm kept the last attribute. battle.c: the store.
    `field-picture-partner-hands-take-palette-1-vs-cartridge`; f23013-23037 at -1: 25 of 25 at 0 px.
  - TIMING / known classes, as the sixth audit's: 40 (seeded), 47b (the clock's tape), 54 f75 / f225, 92 f75, 125 f75,
    127 (seed), 60 / 89 (SPC pace), 61 / 94 (song parks), 62 / 82 (load clock), 95 (the vortex), 121, 125 f182475+, 134,
    137, 156, 159 f111825+ (as before). No other leg differs.
* **The eighth shifted audit of 2026-12-06** (build/_pt77/audit_ri110: samples at 110 + 150k -- off the 25-frame grid of the
  earlier ones -- every leg on the cartridge's clock, build 6263347; FINISHED: 165 of the route's 166 legs, 00_newgame has
  no samples in any audit).
  - **Leg 117b f260-f262 FIXED** (27 / 43 / 22 px, the Tech bar a glyph ahead as the target overlay opens): the menu's
    scheduler C2/81CA-81E6 walks slots X = 0, 8 .. $38 once per NMI flag (`LDY $B0,X / DEY / BMI / DEC $B1,X / BEQ`);
    slot 8 is the screen handler, slot $10 the string task (C2/FA49's spawn, C2/FAA5's loop). The list's A ends `JSR
    C2/BE79 / INC $C1 / RTS` (C2/B488-B48D): BE79 yields at C2/BE98, and the pass it returns in bumps the string task's
    count 1 -> 2 before the scheduler reaches slot $10 -- skipped that pass. Cartridge: C2/FAB2 one visit a frame
    f250-f256 and f258-f262, none on f257; C2/BE79 on f256, C2/BE9B / C2/BECC on f257. The port stepped the task on the
    return frame too. field.c: `g_strWait` (slot $10's count above 1), set where the list's own build returns.
    `field-picture-tech-target-open-holds-the-bar-a-pass-vs-cartridge`; f240-285 at -2: 46 of 46 at 0 px. The same byte
    pair at C2/A6CF (`INC $C1`, the gear panel's slide) and C2/A054 (`INC $C9`, slot $18) went to a workflow.
  - **The workflow's two sites (derived, each verified by a second reader): no picture.** C2/A6CF is C2/A697's, the
    Equip list's way back (A or B on the list, C2/9CEC -> C2/A64D -> A697): the string task loses one pass (variant of
    leg 101, the commit 16 frames after the list's A: C2/FAB2 f15-f23, none on f24, f25-f34) but the bar's text is gone
    from A697's first pass -- 0 px at -2, f10536-10554. C2/A054 opens the ribbon's Equip hover builder (table C2/9B65,
    C2/9B54 from C2/9A13 and C2/9A70; C2/C300 the Config's, C2/C9EA / C2/D07C store 3): slot $18 is C2/E91B's task
    (C2/E92D: the OAM shadow's blank and the nav hand), one pass late -- the ribbon's hand is off screen ($0770 = E300),
    0 px at -2 over the menu's opening and both moves onto tab 0. Neither is modelled.
  - **The Equip list opened again FIXED** (found by the verifier, a built variant, now branch leg 101b: 603 px on
    f10559, 560 .. 45 px to f10576): C2/A41A ends its climb with `LDX #0025 / STX $9698 / LDA $0F00,X / JSR C2/F2F3 /
    INC $00C1` (C2/A441-A44D) -- byte $25 of the candidate list C2/8953 keeps at $0F00 (0 past a short list's end), so
    the bar is blanked when $0D77 holds another id, and the next frame's preview (C2/A5DF) types the piece's line from
    its start. Cartridge: C2/FA49 on f41 ($0D77 = 00) and f42 (62) of the reopen; only f15 on the first open. The port
    had no such call: the old line stood whole. field.c: the list's bytes at $0F00 / $0F62 (`menuEqCandidates`) and the
    call at the climb's end. `field-picture-equip-list-reopen-types-the-line-again-vs-cartridge`; f10526-10580 at -2:
    55 of 55 at 0 px. Byte $25's other writers, derived and each read again by a second reader (disassembly only): none.
    C2/94F1 zeroes $0C00-$1DFF at every menu open (the port's memset at the open); the Tech list writes $0F00-$0F17 and
    $0F30-$0F3E (C2/BCAE, BD23, BD27), the Config $0F00-$0F08 (C2/C20F; its row-7 overrun $0F08-0A, $0F2B, $0F85), the
    naming screen $0F00-$0F05 (C2/E33D, E302, E489), the rest stop at $0F21 (C2/AB80). So $0F25 is 0 unless C2/8953
    itself built 38 pieces or more in the session -- the list the port keeps byte for byte.
- **The ninth shifted audit** (build/_pt77/audit_rj60, samples 60 + 150k, every leg on the cartridge's clock, build
  c9574dc; 165 legs): one new difference, everything else a known class (121, 125, 127, 134, 137, 156, 159, 95, 47b, 62,
  82, 89, 40 seeded, 94 f41310 the park, 60 f6360 the pillars -- every eighth frame in f6320-6400, 0 px between --, and
  the legs' seeded openings 54 / 92 / 125 / 127 f60).
  - **Leg 119 f18060-f18063 FIXED** (240 px, the selection bracket four frames early): the script loop C1/40B0 runs its
    menu pass (C1/40B6 `JSR C1/10FA`) BEFORE its tracks (C1/40CB `JSR C1/4BBE`), and the bracket (C1/1115, the chooser's
    foot `$1D0C,Y / $1D23,Y`) is built only in the pass, one frame in four (CF/E73B). Op 19 on track 3 teleports Crono on
    f18059, a request frame: the cartridge's pass had read 6F, and the next (f18063) reads 4E. The port's pass came
    after its tracks. battle.c: `gPassFeet`, the feet at the tracks' entry, read by the `wasFrozen` pass.
    `field-picture-bracket-keeps-the-foot-of-before-the-script-vs-cartridge`; f18040-18100 at -1: 61 of 61 at 0 px.
    Not moved: the pass's other reads and CD/0009's step, which the ROM also runs before the tracks (no difference
    known); the other pass sites (C1/10E3, the pre-roll's, C1/40A3, C1/40E4) have no tracks after them.
  - **Leg 58 f260: the rule's cut** (19712 px, one picture).
  - **Leg 107 f13459-f13474 FIXED** (3400-3800 px a picture, the 2300 A.D. map's dust under the exit's fade): the lead's
    class dispatches on its phase (C2/3449 -> `JMP ($345D,X)`: 1 = C2/3567, the input frame; 2 = C2/36ED, the step); only
    C2/3567 reads the held `$00F8` and C2/35EC is bank C2's only `LDA #03 / STA $027C`. A's first frame fell on a step's
    arrival: lead `$0DF2` 02 -> 01 and `$00F8` = 0080 on f13456 (`$027C` 01), `$027C` = 03 on f13457, `$1BF6` 02 on
    f13458, `$1D` 0E on f13459. The port's main loop had a second arm on the harness's A edge, after the pass and blind to
    the phase (`talkPressed && owPad`): the entrance on the arrival frame, the fade a picture early over the dust (BG3
    camera `$24` / `$2A` on the world's clock). field.c: the arm is gone (the world self-test holds A in `$00F8`). Derived
    by two subagents, each verified by a third. `field-picture-world-entrance-is-the-leads-input-frame-vs-cartridge`;
    f13452-13478 at -1: 27 of 27 at 0 px; every leg of the route SAME on the cartridge's clock after it.
  - **Leg 157 f21260 / f28610: the battle exit's class** (10430 / 10465 px, one picture each): the fight's exit parks 12
    frames in C7 on the cartridge (`--hookpc C000C7`: CD/3E.. to f21246, C7/09E0-09E9 f21247-f21258, C0/EC71's waits
    f21259-f21263, the main loop from f21264); the port hands back a frame sooner, so one cartridge picture of the water
    has no port twin -- 0 px at -1 before it and at -2 after it (f21252-21268, f28602-28618). The 2026-11-07 decision.
  - **Legs 114 f97010 and 142 f30710 / f32510: the rule's cut** (19712 px each, the last picture before a load's black;
    f97004-97016: 12 of 13 at 0 px), as 130 f12275.
  - TIMING / known classes: 92 f110, 125 f110, 127 (seed), 125 f182510+, 159 f111710+, 94 f41510 (SPC pace / song parks),
    95 (the vortex), 121, 134, 137, 156 (as before).
* **Leg 40, the image outlives a room's load (2026-12-02, partial).** Two workflows (RE agents, skeptics) derived the
  column: BG2's tilemap column 63 ($6C1F + 32r, half b) holds 0100 on rows 0-3, 5, 6, 29-31 (loc 0D6's streamer,
  surviving 0D8's and 0DD's fills, which write only the first 32x32 half and one column -- C0/0A96-0AF3, C0/87F1),
  0000 on rows 4, 7, 10-28 (the X MENU of leg 39, f4652: C2/8096 -> C2/940D clears ALL of VRAM -- a fixed-source DMA,
  VMADD 0, count FFFF -- and its uploads, the C2/85D6 queue's records, never touch that column) and 0D10 later (0DD's
  own column). The port forgot its image at every fill: now only a program the image does not follow (a fight's boot,
  the overworld, a stage, the field menu) makes the next fill forget (field.c g_ringForeign). Leg 40 f3075-f3275: 1561
  -> 1284 px. **The menu's VRAM in the image (2026-12-02):** the switch to C2/8000 clears the tilemap words to 0000
  (known), C2/968D's FC77 puts the font at $7100-$77FF (known, exact), the exchange's CE96 its $7000-$72FF; the words the
  screens' records write from buffers the port's menu does not keep (FBF8-FC0D, FC1B / FC29 / FB92's, FC37 / FC3E /
  FC45, FC4C on the ribbon's tab 3, FC14 / E88A in the exchange and the loader, D198) are not known (field.c
  fieldRingMenuOpen; census in its comment). Leg 40 chained from 39: f3075-f3300 141 -> 1-24 px; every known word the
  cartridge's on legs 33, 39, 40, 49, 54, 55, 66, 73, 82 and the menu tour (a workflow: an RE agent, two skeptics).
  `field-ring-menu-clear-vs-cartridge`. **Column 63 rows 26-28 KNOWN (2026-12-04):** $6F5F / $6F7F / $6F9F are FC45's
  (VRAM $6F40 <- $7E:5C80, $100 bytes) and FC3E's ($6F80 <- $7E:5D00) words from $7E:5CBE / 5CFE / 5D3E. C2/968D runs
  straight (no branch out) to C2/9819 `LDX #2E00 / LDY #4000 / JSR C2/9512`, a fixed-source DMA through WMDATA that
  zero-fills $7E:2E00-$6DFF after the font's uploads -- on every entry; a CPU write watch misses it and saw only
  C2/9622 (the font's build, before it) and C2/ED77's op-00 fills of 0000 (C2/ED31's script interpreter). No screen
  draws those words: the menu tour's 50 drives and legs 33 39 40 49 54 55 66 73 82, the cartridge's VRAM 0000 there
  after every one, and after FC3E's four uploads (C2/8385 hooked) in a visit that reopened on the Config tab (cursor
  memory), where ED77 never ran. field.c fieldRingMenuOpen. Leg 39 f4600 chained into leg 40 (field_ring_cmp `then`):
  f3075-f3300 0 px at -2 (14 before). `field-ring-menu-buffer-column-vs-cartridge`. Leg 40 seeded alone keeps the known
  open below (a seeded start knows no menu). A pre-existing caveat: in a
  room with no BG3 (0A3) the port's edge writers mark BG3 words the cartridge does not hold, which the image now
  carries into the next room (leg 86: 63 such words at the end, on no picture -- f16500-f16808 0 px).
* **Known open:** leg 40 f3100-f3300 (115-165 px in column 0: BG2 at H scroll 1023 shows the
  tilemap's column 511, words no fill of loc 0DD wrote -- field_bg_tilemap.md OPEN. Tried 2026-11-30: taking a leg's
  seed VRAM as the cartridge's tilemaps (every word known) fixes leg 40 but breaks leg 65's seed (a band the field's box
  wrote into the tilemap, which the port's image does not follow, 2012 px); and which words the room's own fill writes
  is not the port's builder's halves. Reverted, not resolved). 2026-12-04: this is the SEEDED leg only -- played on
  from leg 39 (its menu in the image) the column is the cartridge's, f3075-f3300 0 px (above); the seeded port knows no
  word written before its seed (leg 39's menu), and loc 0DD's fill leaves them alone: a harness limit of the per-leg
  audits.
* **Open, under work:**
  leg 85 f21246-f21360 (28-43 px around (196-202, 83-90), loc 0CC: the ring sprite OAM 40/41 at (188, 75), names
  160 / 162 (attribute 29: the second name table, palette 4), the same on both sides; CGRAM, `$051D` and the
  records, the objects' $1300-$17FF arrays and tile 171's VRAM (changed on the cartridge on f21295) are equal too, and
  the pixels under the sprite's blank ones differ as well; neither side's pixels are the sprite's palette-4 colours,
  so the colour math is on (OBJ palettes 4-7 take it) and what differs is its operand there -- the sub screen, which
  carries the OBJ too -- not found yet), leg 63 f25199-f25200 (6 px, line 83: the
  target cursor's OAM 0 / 1 (tile 06, the second h-flipped) the same on the cartridge over f25197-f25201; one of the
  two loses its left / right three pixels on that line -- the PPU's sliver limit, which entry the port's fight drops).
  **Leg 63 FIXED 2026-11-30:** those entries are the selection bracket's (C1/1115, tile 06 at the foot + CC:F604), and
  battleBracketRender painted entry 0 first, which the line limits' list takes as OAM's last: entry 3 lost the slivers
  instead of entry 0. Painted 3..0 now; check field-picture-bracket-entry-zero-is-in-front-vs-cartridge.
  **Leg 85 FIXED 2026-12-01:** the "colours not the palette's" were the frame's brightness (13); the isolated OBJ
  layer is the picture there, each pixel its palette colour doubled: TM = TS = 13 (OBJ on both screens), CGWSEL 02,
  CGADSUB 17, so the orb is its own operand. The port added the map's pixel. field.c g_colObjOnSub; check
  field-picture-obj-is-its-own-sub-pixel-vs-cartridge.
- **The full-frame audit** (build/_pt77/scratch_tools/s310_fullaudit.py: EVERY frame of a leg by picture hash, the
  cartridge's thumbnails cached in build/_pt77/carthash; first pass build/_pt77/full_a, build e26fe41: 4,829,402 frames,
  70,189 differ, 9,647 runs, 71 of 167 legs clean). Triage (two readers an item, build/_pt77/fix_round1/triage_result.json):
  53 items the known classes, 4 new timing (leg 121's fight intro: the boot's upload pace; 92 f98819: the fight -> field
  picture latency), 45 port bugs. **Round 1 FIXED (14 items, each re-derived, reviewed and re-audited; no new run in the
  13 legs):**
  - **Main-loop foot stores against the NMI chain** (35 x26, 63 f24498, 67 f2260-61 f5483, 92 x8, 127 f30585): the only
    script writers of a combatant's foot inside an action are the teleport C1/5631-564A and the orbit arms C1/6D43-6D4C /
    C1/6DEF-6DF8; every consumer in the chain (CF/ECC2's combatant arm, the parts' link CF/F9D3, the compose CF/E83A) runs
    before them. battle_move.c: battleNmiFootX/Y (the foot of before a script store, gOamPosScript's mark) read by
    battleLinkParts and battleFxObjFollow; battleAscOrbitCmbArm calls battleAscFootMark.
  - **Op E0's brightness** (97 f26540, 122 f78747): C0/3AE7 stores 0F to $0119 over an armed fade's step; ct_vm.c sets
    the picture's copy too (and op E2 when $0117 bit 7 was clear).
  - **C0/00BF's order** (122 f2346, f63122): FD/C2C1 and the palette records before C0/A810 (whose C0/7170 uploads a
    claimed palette): ct_vm.c moves CtHdmaTableBuild + ctObjSlotFrame before the activation pass.
  - **FF 9E and C0/21E1 entry 0C** (95 f82905-83059 and the pose loop f83082-83208): C0/41C8 parks on C0/264F, 106
    waits (BG rebuild to BG2, the channel-2 wave $1DFD = 11, a window circle grown and shrunk by C0/2725); ported with
    its picture (window 1 over part of the main screen, BG2 per line). OPEN, recorded in field_hdma_tables.md: the
    indirect HDMA bytes read one pass ahead, modelled at C0/26F6-271B only.
  - **Op A8 in the init pass** (137 f62643-65480): C0/55A0's body on the tile bytes as they stand (replaces a stand-in).
  - **Menu**: C2/F988's value restart only on an idle task slot (82 f165-166); the Equip way back's kept clock cells
    (92 f31224-29); the ribbon move's kept hover C2/9A4D (100 f23352); C0/1A99-1AA9's ring cursors (156 f38023-38971).
  - **World**: C2/7759's dust phase is the WRAM word $7E:01E2 (134 f1267-1370).
  Checks: field-picture-*-vs-cartridge, one an item family. Round 2 open: the $993A menu pass's consume frame (12 items;
  derived, build/_pt77/fix_round1/result_1.json), the fight boot over a field (snow tables, CC/E1B0's OBJ words), the
  ring's unknown tilemap words (40, 93), nine field items (result_2.json), the circles C0/21E1 entries 7-0A.
  **Round 1b FIXED (the fight boot over a field, the map cells; re-audited 10 legs, no new run):**
  - **C0/1899-18A0** (136 f804): the fight's entry builds FD/C2C1 with $53 bit 7 set: the wave phase $1DFB does not step.
  - **CC/EE8C-EECB + CC/E1B0** (111 f8131-8134, 110, 114, 135): the boot fills $7E:2F00-$38FF and ships $7E:2D00 x $0C00
    to VRAM $1800 on the boot NMI's step 3; field.c fieldBootObjSheet on CtBattleBootSheetFrame.
  - **Map cells vouched** (40): a cell of $7E:3000-$7FFF comes from the port's packets only where every writer was seen
    (field.c g_ctMapVouch, lz.c g_ctLzMapVouch, room_bg.c bgRec).
  Legs after it (frames that differ, full_a -> full_i8): 137 8083 -> 5235, 110 17 -> 2, 111 9 -> 0, 114 29 -> 22,
  40 315 -> 306, 135 4 -> 2, 136 3 -> 1; 93 stays 8 (the menu's BG2 buffer $7E:3E00 is not modelled).
  **Round 2 FIXED (labs 5 and 6, 2026-12-08):**
  - **The battle menu pass against the waits** (result_1.json's ROM map): CD/027F's two CD/3E7D waits step without
    C1/10E3's pass (91, 116, 127, 135, 137); the head runs before the same interval's V-IRQ D1/FE97 (102's flee band);
    C1/40A3 `JSR C1/10FA` passes and steps before C1/40A6 `INC $A013` (80, 100, 102, 109, 138); C1/4058's INC behind a
    close takes `$A0FD` 01 -> 02 and CD/0453 is entered with no step (65). Every audited frame 0 px, no new run.
  - **Field**: C0/881E's lead step off B0 through C0/3040 (93 f26686); the OBJ sub operand mixed once (134 f14011);
    C0/7F7E's clear of $7E:1D00-1DFF (134 f16342-21045); C2/2CC1's sprite packets 27DE / 2826 / 2854 (150 f24084);
    CD/010A's dissolve runs (137 f34547); the fixed circles C0/2514 / C0/2589 as BG3 window 1 (137 f60196-69274).
    Leg 137: 8083 -> 604 frames differ, leg 134: 4821 -> 30.
  - **Open**: 137 f66667 (the circle's last frame, black on the cartridge: not derived); 137 f26157 and 110
    f37120 / f37127 follow one-frame shifts from a fight exit and a room load (the timing class); 107 f14761 (the faded
    enemies leave OAM a frame early: writer not found).
  **Round 3 (full audit full_c with 4e25800: 70189 -> 56608 differing frames over 167 legs; labs 5-8, 2026-12-08):**
  - **FIXED 107 f14761**: the battle NMI's CD/0997 `JSL C1/000C` composes the OAM (CF/E83A, vPos 225) before
    CD/09AF runs the background program (op 80 1B `INC $9FFA..$A001` at vPos 64): the compose reads the hidden flags
    `$9FF7,X` the frame before left. battle_nmi.c battleOamPrioBefore snapshots them (gOamGateHid). 62 -> 0 px.
  - **FIXED 121 (harness)**: the cartridge's clock (CT_APUTAPE) did not price C7/0192's teardown (~304 master cycles,
    real C7 time under the rule): the fight boot's `JSL C7/0004` (C0/1BAB) returned before the vblank where the
    cartridge's returns past it, so the stager C1/0023 ran a frame early and the whole fight and what follows drifted.
    The game's own clock was already right. audio.c prices the teardown in tape mode. Leg 121: 18138 -> 38 frames.
  - **Classified**: 134 f4-28 (seed on the overworld), f382 / f1207 / f11834 / f12868 (NMI-off cut), f21013 (battle exit);
    82 f4237-4238 = the torch class (s310 prints the first 400 runs only: a removed run shifted the window).
  - **Open, derived**: 137 f66667 = the FIRST picture of C0/2589 (`FF 9A`): its stores to `$7F:1520-1523` (TM/TS/TMW/
    TSW, channel 4's indirect data, read live) reach the picture a pass before the tables and shadows of the same pass
    (CGADSUB still 00): BG3 alone, black. A per-routine look-ahead fixes it (build/_pt77/fix_round1/L6_item1_option.patch)
    but field_hdma_tables.md forbids new per-routine prediction: needs the general next-pass look-ahead of the indirect
    bytes. 93 f54634 / f54706 / f54722 = the menu's BG2 / BG3 buffers ($7E:3E00 / $4E00 rows 32-63 / 58-63, records
    C2:FBF8 / FC06 / FC45 / FC3E) left in the field's VRAM: being modelled (lab 8). 121 f48874-49126 (Crono's sprite
    every 7 frames, loc 19C): not looked at.
  - **93 (menu buffers, 2026-12-08)**: field.c models C2's tilemap buffers $7E:3E00-$5DFF (C2/ED31's ops 00 / 02 / 04,
    the ribbon, the Equip tab and screen; every other writer poisons) and the four records FBF8 / FC06 / FC45 / FC3E;
    move.c keeps a per-word provenance of $7E:C800-$DFFF (gBgKnownW) so the column DMA's 32 words ship the map image's
    tail (C0/A33B -> $7E:B500) as known. f54706 / f54722: 88 -> 52 px, f54634 6 px; what is left is a 1-px column at
    x = 0 with every ring word right (a draw-time pairing in scene.c RingOv, not a word). A poison forgets only the spans
    of the records a writer not followed may queue ($6400-$67FF, $6F40-$6FFF); field_bg_tilemap.md sec. 7.7.
  - **FIXED 121 f48874-49126 (2026-12-08)**: ct_vm.c's RETURN carried a reclaim (op 0xAE's tail C0/2E8F -> 2E74,
    `$1680 = $1780 = $1601 = $1681 = $7F0B01 = 0`) for a follower on a looping animeset, a stand-in for C0/3002 the ROM
    does not have: C0/5F74-5FB5 touches only `$1C00` / `$7F0580`, and 3002's arms (A26B / A2CE -> 9F6F -> the idle chain
    A1E9 / A211 / A22A) never write `$1780`. Marle's and Lucca's `AA 00` returns onto their B0 (f48736) keep `$1784` /
    `$1786` = 01 on the cartridge; the reset put their idle clocks a frame late, and the trail's walk at f48873 lost its
    first step to the anim queue (C0/C9A6). Removed; 38 -> 0 differing frames (s310), legs 120 / 17 / 22 / 36 still 0.
    Open: `$1A03` / `$1A05` / `$1A07` (AB10's move counts) read 00 on the cartridge and 01 on the port in this leg, not
    in the picture.
  - **FIXED 121 `$1A03` / `$1A05` / `$1A07` (2026-12-08, L12)**: the port kept the step ticket in sc->cycles only;
    WRAM held CtVmMoveSnap30B3's 01 (C0/30B3 writes it, C0/A810's AB0D takes it back to 00 the same frame) from
    f2736 / f26729 / f47765 and missed the followers' 27 -> 00 countdown at f48679-48718. ct_vm.c vmTicketPublish
    stores the ticket where the ROM does (the arm 4FD2 / 5113 / 52AD / 53FA, the snap 3092 / 30A2, the stops, the
    integrate AB0D / AA18 / the clamp). The measurement exposed C0/ACFD's stall AF27: only `STZ $DB / $DD`, so the
    ticket, `$7F0B00` and 98's `INC $1A80` stand and A810 counts it down at zero speed (party3_field: `$1A37` 0C -> 00
    f64-f76, next issue f77); the port zeroed the ticket and the task. Checks leg-window-step-ticket-countdown and
    vmdiff-wmask-party3's stall mutation; 24 legs' port pictures unchanged frame by frame. Not mirrored: the
    prio-7 RETURN's and the PCs' B0 arms' ticket writes (WRAM only, the same frame's value matches).
  - **FIXED 93 f54706 / f54722 (2026-12-09, L11b)** (52 px, x = 0): BG2's stale left column holds word 0000 =
    character 0 at VRAM $1000 (FD/C0D7 `$210B` = 11), which on the cartridge holds the fight's last effect OBJ sheets:
    CD/3ED2 (the NMI's CD/3EB4 -> CD/3E8E) ships them from `$7E:2D00` to CD:1308's words $0C00-$1600 (a VRAM DMA probe
    of leg 93 found no other battle writer in $0C00-$1FFF). battle.c hands each sheet to the field's image (hook group
    -3), battleObjVramLeave returns $0000-$17FF, and scene.c draws characters 0-255 from the image where field.c's
    `g_lowKnown` says every word is known. Pinned: field-picture-fight-sheets-are-low-bg-characters-vs-cartridge.
  - **FIXED 93 f54634 (2026-12-09)** (6 px, x = 0, y 51-56): BG2 word `$7E:D0BE` = 1C00 (a column DMA's tail) was right
    in the port's WRAM but forgotten at every fight's boot (fieldMapVouchForget). MEASURED on the rule's cartridge
    (PEEK_WRITEWATCH=D0BE:2, leg 93): its CPU writers are C3/07BB and the effect load CD/1070 / 1159 / 1189 only, and it
    holds 1C00 from before f30000 to f54636 across the hall's fights. room_bg.c CtVmBgKnownFightEnter / Leave keep, at the
    ack, each word of $7E:C800-$DFFF that was known and that the fight left as it was (the port's battle writes that RAM
    as the cartridge's: CD/1052's fill, CD/107D's blocks). Leg 93: 4 -> 1 differing frames (f51736 left); legs 20, 100,
    139 unchanged. Pinned: field-picture-fight-leaves-bg-words-known-vs-cartridge.
  - **93 f51736: the fight's picture alignment, not the port** (2875 px at port -2; derived 2026-12-09): the first
    picture after a fight's exit tail with no fade (loc 0B0, the fog on BG3 drifting 1 px per 8 frames). The cartridge's
    pictures 51735 / 51736 / 51737 are A (old fog, the fight's pose 1) / B (new fog, pose 1) / C (new fog, the field's
    pose 2); the port's A / A / C. The WRAM is the cartridge's frame for frame (dumps at 45000 and 51734-51737:
    `$7F:3415-3420`, `$346F-3472`, `$1D87-$1D92`, `$051D`; `$0153` / `$0158` match once the port's dump, taken
    mid-iteration, is read one frame on): the drift's ticks, the ack and C0/0304's waits are on the same frames. B is the
    tail's last D1/F4C0 picture (its scroll from `$2C70`, no OAM DMA); the port has no picture for it because a fight's
    pictures align at P + 1 and the field's at P + 2 (the fight's pad a frame behind: docs/TESTING.md, "THE ALIGNMENT"): leaving the
    fight the alignment moves a frame and the cartridge shows one picture more. Every other return hides it (the tail is
    black). Drawing the ack's frame as the fight's (field.c, tried in lab 5) moved the difference to 51737 (12587 px).
  **Round D (full audit of the 89 legs that differed in full_c, build 2c39b38, 2026-12-09):** 56608 -> 38464 differing
  frames; 121 18138 -> 0, 93 4 -> 1, 137 602 -> 600, 107 4 -> 3; no leg worse, every other leg's runs as full_c's. What
  is left is the classes above: the seed (127, 125 f4-140, 54, 92), the load clock (82, 62), the SPC / C7 pace (125
  f182242+, 159, 60), the clock's tape (47b), the vortex (95), the fight's pace (137 f23750-24345), and single frames at
  a load's start (the NMI-off rule's phase-0 cut, as 114 f93350's: 03 f1116 has lines 134-210 of the frame before).
  **The seed class is the per-leg cut (2026-12-09):** a leg played on from the previous leg's start, one pad (the
  audit's port seeded one leg earlier; build/_pt77/scratch_tools/s310j_joined.py): 127 17368 -> 2 (from 126), 54 310 -> 1
  (from 53), 40 306 -> 9 (from 39), 125 5878 -> 5741 (from 124: f4-140 gone; f182242+ is the SPC / C7 pace). What is left: 54 f26897 the NMI-off cut (19712 px); 40 f2910-f3054 every 16 frames,
  19 px in column 0 (lines 147-170: the tilemap's column 511 holds words written before leg 39's start, the provenance
  limit above); 127 f17299 and f32040, the ack frames of two fights whose screen stays lit (`$0119` 0F, the NMI D1/F4C0
  -> C0/EA63 on that frame): the fight -> field alignment of 93 f51736 (the clouds a step apart, 4052 / 31285 px). A seed
  inside a leg (state_at) breaks the clock's tape (`aputape: MISMATCH at store 0`), so a join starts at a leg's start.
  91 + 92 (39099 characters of pad, past Windows' command line) runs with `J_CONCAT=1`: the cartridge's side is the two
  legs' own runs one after the other (leg i starts from the state leg j leaves; the clock tape's APU cycle is absolute,
  91 ends at 1658398319 and 92 begins at 1664789446), the port's pad goes by `--walkfile`. Checked against a true join:
  53 + 54 gives f26897 alone either way. 92: 6 frames (f4-150 gone). f1996, f5623, f23130, f23954, f27854 are the
  NMI-off cut (the dark frame entering loc 1F1, `$0119` 00, the NMI C0/EA63 -> 015E: the cartridge holds lines 134-210
  of the frame before, 19712 px; the port is black); f98819 is a lit fight's ack frame (`$0119` 0F, D1/F4C0 -> C0/EA63).
  **Round D classified by the cartridge's RAM (2026-12-10, build/_pt77/scratch_tools/s320_classify.py):** each
  differing frame of the 88 legs against a --monitor of $0100 / $0119 / $0501 / $0117 on f-2..f+1. CUT (a dark frame
  where $0501 or $0100 changes: the NMI-off cut) 207 frames; LITEXIT ($0501 F4C0 -> EA63 with $0119 lit) 29; the rest
  is the ledger's known runs: the per-leg cut from f4 (125, 127, 54, 92 and 40 joined above; 134 joined to 133: f4-28
  gone, 5 left, all classified -- CUT f382 f1207 f11834 f12868, LITEXIT f21013), 62 / 82 (load
  clock), 60 / 89 / 61 / 94 / 159 (SPC pace, song parks), 47b (the clock's tape), 95 (the vortex), 137 (the fight's pace)
  -- and one new: **110 f37120 / f37127 (open)**, two frames of loc 18D's fade-in (`$0119` 01 at f37115 .. 0F at
  f37129, a step a frame; the port's ramp the same). The cartridge's picture there sits BETWEEN two of the port's steps
  on every line (mean 41.9 against 45.5 at -2 and 34.0 at -3; no line equal to either), with the CGRAM shadow $7E:0920
  identical on both sides at f37115-37122: not the palette, not a mid-frame INIDISP cut. Channel by channel against the
  port at -2 the cartridge's value is the port's or one to two output steps lower, by VALUE not by place (port 63 -> 59
  everywhere, 65 -> 65, 52 -> 52, 44 -> 39 or 44): a per-colour mapping, not a whole step of the ramp.
  **Derived (2026-12-10): the load clock.** The cartridge's CGRAM changes on exactly those two frames (100 colours on
  f37120, 30 on f37127): loc 18D's palette animation (FD/E39C's records at $7E:0520, written to the live page
  $7E:2200, uploaded the frame after). Its counter $0524 stands at 04 on the cartridge and 03 on the port when the
  ramp starts (f37115), so the port's colour change lands a frame later (f37119 against f37118, the change back f37133
  against f37132) while the brightness ramp is aligned: a combination no lag of the port's matches. The tick it lacks
  is the play clock's too: $0400 is equal from the leg's start to the NMI-off load 18B -> 18D (both stop at f35667),
  where the cartridge's clock resumes at f35693 and the port's at f35694 -- the load ends a frame later on the port,
  and every NMI-on counter (the clock, the palette animation) stays a step behind for the rest of the room. The class
  the user closed on 2026-10-13 (CLAUDE.md: NMI-off loads); 110 leaves the open list.

## The audit of the legs: CLOSED (user decision 2026-12-10)

Every differing frame of the whole-route audit has a class, and the user kept both timing decisions: the NMI-off load
clock (2026-10-13) and the sound's pace / SPC fade lattice and the rolls it moves (2026-11-07) stay timing, not
reproduced. The classes, for the record: CUT (207 frames, the NMI-off cut at a load's start under the phase-0 rule),
LITEXIT (29 frames, a fight's ack with the screen lit), the per-leg seed cut (legs 125, 127, 54, 92, 40, 134: gone
when played on from the leg before), the load clock (62, 82, 110), the sound's pace and song parks (60, 89, 61, 94,
159, 125 from f182242), the clock tape (47b), the vortex (95) and a fight's pace (137). No difference is left open in
this audit; a new one found later is a port bug until it is shown to belong to one of these classes.

## Source notes (moved out of the source, 2026-12-10)


* **Leg 29, the ball's re-drawn victim: the measurement** (comment in `src/core/battle/battle.c` at the C1/8DE4 arm). C1/8DF7-8DFF
  `TXA / STA $AD8E / TXA / STA $AECC / JSR C1/AD09`: the drawn PC is the victim list's first and the mask `$AE95` the
  animation's roles come from (CC/F186: `$A017`). MEASURED on the rule's cartridge, playthrough leg 29 (the fight from
  f778): the ball's turn chose Lucca (01) on f1422; she fell before it acted, and on f1686 the re-draw gives Marle
  (02): `$AD8E` 02 by C1:8DFB, `$AECC` 02 by C1:8DFF, `$AE95` 0020 by C1:AD31, so `$A017` is 02 and the ball rolls to
  her. The port kept `$AECC` 01 and `$AE95` 0040 -- the script's target the fallen Lucca, the ball rolled the other
  way (up to 1378 px, f1724-f1800) though the hit landed on Marle.

Detail that stood as comments in `src/app/field.c`; the code keeps the ROM reference and points here.

* **CT_SEED_LOADFADE: a WRAM seed taken inside C0/2848's ramp (legs 119, 121)** (`src/app/field.c`, above `{ const char* sl = getenv("CT_SEED_LOADFADE");`).
  A WRAM seed taken INSIDE that ramp (`--loadwram` of a cartridge state whose CPU stands in the loop C0/284D-2864,
  `$0119` between 01 and 0E): no byte of WRAM says so -- the loop is the program counter -- so the harness that made
  the seed says it, CT_SEED_LOADFADE=1 (tools/playthrough.py asks the cartridge: the state's first frame writes
  `$0119` at C0:284F). The ramp goes on from the seed's `$0119`: one INC a frame, the input dead, the scheduler
  under C0/00BF, the main loop back on the frame after the $0F iteration. Without it the port's main loop ran from
  the seed's first frame at the seed's brightness (playthrough legs 119 and 121: eleven frames ahead, the screen at
  4/15 until the next load).
