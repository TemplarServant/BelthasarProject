# What the port passes over in silence: the census of 2026-12-23

Why: world 6's script calls C2/7C4F and C2/7C48, which store the story bytes `$7F00DA` and `$7F00CE`. The port printed
"UNDERIVED native", went on, and the story could not reach Lavos from the Black Omen. The question here is what else is
like that: every place in `src/` that meets something it has no code for and steps over it, holds, or takes a default,
and who gets there in the ROM's data.

How: seven areas were read, each of the ROM's dispatch tables against the port's cases, and the reach was counted over the
data (field scripts, overworld packets, AI scripts, animation tracks, effect programs, items). What came out as serious or
undecided was read a second time by somebody trying to refute it. **Nothing was run**: neither the port nor the cartridge.
A line below says what the code and the data say, not what was seen on a screen.

The control: the reader of the overworld was not told of world 6. It found C2/7C4F and C2/7C48, and op 33 with them.

`tools/silent_gap_census.py` repeats the part that can be counted (sec. 5).

## 1. Changes the story or a fight

| where | what the ROM does | who reaches it | the port |
|---|---|---|---|
| `world_vehicle.c` `obNative`, op 34 -> C2/7C4F, C2/7C48 | `STA $7F00DA`, `STA $7F00CE` from `$00` | world 6, `$7F:0AAF`, `0C7F`, `0EA2` and `0C86` | prints and steps over: script 1CF never sees `$7F00DA` = 2, so 06B leads to the last fight with Zeal again -- **closed** (check `black-omen-after-zeal-vs-cartridge`) |
| `world.c` `obRun`, op 33 (C2/17D2) | queues a VRAM upload, 8 bytes | world 6, `$7F:0C10`-`0C38`, six times | the object parks: no fade-in and no way out to 1D3 -- **closed** (check `black-omen-after-zeal-vs-cartridge`) |
| `field_menu.c`, the Load screen | **New Game+**: C2/E66D (`$30:7FE2`, `$9392` = 78), C2/E75D (left / right), C2/E6AE -> FF/FAED | any battery on which loc 1DF ran `FF 9F` | the flag was written and never read: a finished game started from nothing -- **closed** (check `menu-boot-loader-new-game-plus-vs-oracle`) |
| `menu.c` `CtMenuItemApply`, item C9 | **Power Meal**: C2/B10D rolls against C2:B13D (5, 20, 50, 100) for ONE character: HP and MP full, HP full, MP, HP | the item is given in 08A; enemies 92, A1, A2 and C1 carry it for a charm | HP and MP of the whole party, always |
| `battle.c` `battleDispatchScheduled` | C1/B9FA-BA2A asks FD/A8A5 of EVERY participant of a dual or triple tech | a partner felled by poison between the last sweep and the action; blows and statuses are the sweep C1/B575's | **closed** (battle_dual_triple_techs.md sec. 6) |
| `battle.c`, `$CD02` | Start pauses a fight (D1/E81E, CD/3E44) | 513 of 522 fights | nothing pauses. In PR 476 |
| `battle_effects.c` `battleFleeProgOp`, op F8 (CD/17BE) | copies a colour; program 8E does it 87 times (29, three rounds), three frames apart | enemy CB's tech A5 (loc 1DB), and nothing else | **closed**: run on both sides, the port's action ended 261 frames early and no colour turned; ported, every picture is the cartridge's (battle_fx_program_census.md, "Op F8") |

## 2. The player's hand

| where | what the ROM does | the port |
|---|---|---|
| `field_menu.c` `cio.start = 0` | Start in Config's button editor puts the default buttons back (C2/C188) | the handler is there, its input is a constant 0 |
| `field_flow.c`, the title's pad | any button leaves the title; L or R held goes to the demo ($7E:5B99) | A and Start only. In PR 476 |
| `field_flow.c` `fieldSoftReset` | L+R+Select+Start resets the console in a race, and does nothing in the title's first frames (`$0396`) | the room again; a reset. In PR 476 |
| `field_menu.c`, the Load screen | Select+Start on the SECOND pad erases the save under the hand (C2/E61B, E891, E8B7) | **closed** (boot_loader.md sec. 5) |

## 3. The picture

| where | what is missing | who reaches it |
|---|---|---|
| `obNative` 26A8, 27DE, 6400, 65B2, 68F4; `CtWorldObjOp4E` C6:E7FA, E90F, E9F5 | world 0's turning map (script 159E), whole | the Day of Lavos after a lost last fight, the first time and every other one after it (loc 1DC sets `$7F01F4` bit 0) -- **closed** (lavos_defeat_map.md) |
| `CtWorldObjOp4E` C6:E318, E340, E368, E391; op 48; op 34 -> C2/7BD8 | the falling Omen's window circles, its glow, the tiles op 33 uploads | world 6 -- **closed** (the same check) |
| `ct_vm.c` `ctTileCopyQueue`, 16 places | the host's copy of the 17th map rectangle; the ROM's own map in `$7F` is right | locs 047 and 100; no loss found, it is read again after the load |
| `ct_vm.c` `colorGated` | which sprites a window clips is a stand-in, not the PPU's enable | 25 scripts; no difference measured |

## 4. Looked at and closed

- **Not reached** by any data scanned: field ops 5D and 7B and the 32 opcodes of the ROM's own halt; FF A0 and up;
  sequence entries 8, 12 and 16-31; overworld ops 06, 2D, 3A, 41, 42 and 50; AI condition 0F and action 05; animation ops
  31, 3B, 3C, 4D, 4E, 4F and 5F; effect ops E4, B4 and B5 (in programs no action names) and nine more in none; sound
  command 71; an object class past 7.
- **Reached, without effect**: op DC (`$7E:010A-010E` has one reader, the arm for a fight's outcome 2, and no store of 2
  exists); op D2's scratch bytes; op 47's length in three scans that never meet it; init op 96 at loc 047.
- **Closed 2026-12-24, no difference**: op 06 on the track of a co-actor that is FF in an enemy's action. One fight
  does it (enemy 18's counter, scene 1D3): same length, same pictures.
  [battle_co_actor_ff_and_stale_mark.md](battle_co_actor_ff_and_stale_mark.md) sec. 1.
- **Closed 2026-12-24, repaired**: op 12 on track 4, the whole list slides (Black Hole; the enemies' AA and AB never have a third
  victim: battle_enemy_anim_script.md, "op 12 on track 4"). Ops 73 / 74 with role 08: `$A014,X` is read for the sixth victim
  too, and the matrix index is the ROM's 8-bit sum (C1/6081), which a role nobody fills reaches: tech 5D on five victims
  runs its track 13 with role 08 = FF and stores object 5's byte at `$A3DF+36`. Measured with Water II (26) on six enemies
  and 5D on five, staged fights: the matrix, `$AB4F` and the pictures are the cartridge's.
- **Undecided**: the seven refusals of a window or sub-screen setting in `host_text.c` and
  `field_window.c` draw nothing when met and touch no state; no scan says whether a scene meets one.
- **Closed 2026-12-24, repaired**: effect ops AD, AE and DD, the triangle between three enemies (program 13, the enemies' tech
  1A). battle_fx_program_census.md, "the triangle between three enemies".

What was not read: every store of every handler that HAS a case (ops 3F and 40 of the overworld were found to leave two
operands out, and nothing uses them); the menus' Equip and Form screens line by line; the NMI's jobs one by one; the scripts
of eight locations that no exit names and that do not unpack (1C0, 1C4-1C7, 1CD-1CF).

Before this: [marker_census.md](marker_census.md) (2026-12-12) classed what the comments of `src/` say of themselves.

## 5. The check

`silent-gaps-none-new` runs `tools/silent_gap_census.py`. It walks the ROM's data, both ways at every branch, and looks for
each value met among the cases of `src/`:

| dispatch | values met |
|---|---|
| the field's ops (C0/5D6E), in play and at the load; op FF's operand | 220, 100, 34 |
| the overworld's ops (C2:0F91), the routines op 34 and op 4E name, op 35's classes | 70, 38, 34, 20 |
| the enemies' conditions (C1/B80D) and actions (C1/B88D) | 26, 16 |
| the animation's ops (C1/7A6B), the effect programs' (CD/16B5) | 127, 108 |

A value with no case that is not on the tool's list `KNOWN` fails it. When a case lands, the run says `closed` and the line
can go; a closed line does not fail, so a repair does not have to touch the tool in the same change.

It sees a case that is MISSING. It does not see one that is there and leaves something out, nor secs. 1 and 2's menu and pad
lines, which have no table to walk: those were found by reading.
