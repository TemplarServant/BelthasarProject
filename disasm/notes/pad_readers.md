# Who reads the pad, and which word: the button map outside the menus

Config's Control Pad (Custom) keeps eight masks at `$7E2993-$299A`. Whether a reader follows them depends only on the
word it takes. Every row was read in the ROM (`tools/romdis.py`), from a scan of every absolute, long and direct-page
access to `$F0-$FF` and `$4218-$421B` in the code banks; "port" is the reader's counterpart.

## The words

The NMI's pad latch, `JSL C2/8002` -> C2/84D2, from C0/EC15 (field), C2/031B (overworld), CD/091A and CD/09C6 (fight).

| word | what | made by |
|---|---|---|
| `$F0/$F1` | raw, new presses | C2/8527-852D |
| `$F2/$F3` | raw, held | C2/8502-8517 |
| `$F4/$F5` | raw, new presses plus the repeat | C2/852F-853E |
| `$F6/$F7`, `$F8/$F9`, `$FA/$FB` | the same three, decoded | C2/8545-85AD |

Raw low byte: 80 A, 40 X, 20 L, 10 R, 08 B, 04 Y, 02 Select, 01 Start. Decoded low byte, with the mask each bit comes
from and its factory button (C2/FCA9): 80 Confirm `$2993` A, 40 Menu `$2995` X, 20 Page L `$299A` L, 10 Page R `$2999` R,
08 Cancel `$2994` B, 04 Map `$2997` Select, 02 Dash `$2996` B, 01 Party `$2998` Y (src/core/room/player.h `CT_PAD_*`). C2/8555 sets a
bit when all of its mask is held, so one button may set two (B: Cancel and Dash). The high byte is the directions, 08 up,
04 down, 02 left, 01 right; no map moves them. START is in no decoded bit: only raw readers see it.

## The field

| ROM | word | reads | does | port |
|---|---|---|---|---|
| C0/0097 | `$F0` raw, new | all | ORed into `$0151` | ct_vm_tick.c CtSceneTick |
| C0/009C | `$F6` decoded, new | all | ORed into `$0150` | ct_vm_tick.c CtSceneTick |
| C0/02A0, 02A5 | `$F6`, then `$F0` | any | the game over's wait | field.c (goPhase) |
| C0/18D9, 18F7 | `$F0` raw, new | Start | the pause (start_pause.md) | field_flow.c fieldPauseInput |
| C0/1916 | `$F6` decoded, new | Party | the box to the other side, or the party exchange | field.c |
| C0/1920 | `$F6` decoded, new | Menu | the menu | field_flow.c fieldMenuOpenInput |
| C0/1AAC | `$F6` decoded, new | Confirm | the box's wait, talk, chests | field_frames.c fieldTalkFrame |
| C0/1AE7 | `$F7`, new | Down, Up | a choice's cursor | ct_vm_actors.c CtSceneDecisionInput |
| C0/1AF2 | `$F8` decoded, **held** | Confirm | takes the choice | the same |
| C0/1B0C | `$F6` decoded, new | Confirm | spends the press | the same |
| C0/88F3 | `$F9`, held | directions | walking | player.c |
| C0/8925-8A3C (8 sites) | `$F8` decoded, held | Dash | the run | player.c |
| C0/66A6 (op 2D) | `$F8`, then `$F9`, held | any | a script's branch | vm_ops_flow.c CtVmPadBranchFamily |
| C0/66B3, 66BD (ops 30, 31) | `$F8` decoded, held | Dash, Confirm | the same | the same |
| C0/66C7-6710 (ops 34-39) | `$F2` **raw**, held | A, B, X, Y, L, R | the same | the same |
| C0/671A, 6725 (ops 3B, 3C) | `$0150` decoded, latched | Dash, Confirm | the same; spends its bit | the same |
| C0/6733-6779 (ops 3F-44) | `$0151` **raw**, latched | A, B, X, Y, L, R | the same; spends its bit | the same |

A script picks the button or the use by its op: ops 34-39 and 3F-44 name a button and stay on it under any map.
C0/0C10 clears `$0150/$0151` on a location load. C0/1916 is polled before C0/1920. The box machine C0/1F87 reads no pad.

## The overworld

| ROM | word | reads | does | port |
|---|---|---|---|---|
| C2/3572-35AB | `$F8/$F9` decoded, held | Confirm, Menu, Party, Map, Up, Down, Left, Right, in that order | on foot: enter, `$027C` = 5, 9, 6, a step | host_world.c, field_worldloop.c |
| C2/30CF | `$F8` decoded, held | Confirm | boards a vehicle | world_epoch.c |
| C2/44C2-4501 | `$F8/$F9` decoded, held | Confirm, Party (the time gauge), Menu, Map, directions | the Epoch | world_epoch.c |
| C2/4DDA-4E13 | `$F8/$F9` decoded, held | Confirm, Menu, Map, directions | the pterodactyl | world_dactyl.c |
| C2/66EB | `$F6` decoded, new | Cancel | closes the map | world_map.c |
| C2/6B62-6B87 | `$F8/$F9` decoded, held | Page R, Page L, directions, Confirm, Cancel | the time gauge | world_map.c |
| world scripts, ops 22 / 23 | `$F1`, `$F0` **raw**, new | any | closes a script's window | world.c |

## The fight

The fight reads the held decoded word once a frame: CD/0348 `LDA $F8 / STA $CC99`, and CD/0342-0395 makes the new presses and
the repeat out of it into `$CC97`, ORed into `$EE/$EF`, which the menu pass C1/10E3 reads (battle_command.c).

| ROM | word | reads | does |
|---|---|---|---|
| C1/1198 | `$EE` | Menu | Attack at once, with the cursor memory on (`$A0D4`) |
| C1/11D2 | `$EE` | Confirm | opens the row |
| C1/132E, 133A; 143D, 1449 | `$EE` | Confirm, Cancel | the Tech and the Item list |
| C1/1475, 1481 | `$EE` | Page L, Page R | the Item list's pages |
| C1/156E, 15E8 | `$EE` | Cancel; Confirm **or Menu** (`AND #C0`) | the target |
| CD/01F2 | `$F8` decoded, held | Confirm | cuts a message's dwell |
| CD/0953 | `$F8` decoded, held | Party | the windows to the other side (battle_effects.c battleWindowSideFrame) |
| CF/E70B | `$4218` **raw**, held | L and R | the run away (battle_hud.c battleFleeCounterFrame) |
| CF/E6E0 | `$4218/$4219` **raw** | any | the demo fight's abort |
| D1/E81E | `$4219` **raw** | Start | the pause (start_pause.md; battle.c battlePauseFrame) |

Running away stays on L and R under every map. D1/E84B, E86A (R and L in the pause) and C1/834B (controller 2) sit behind
developer bytes that are 00 in the ROM (CD/3FFF, C1/FFFF).

## Elsewhere

The $C3 stages (title, race, endings) take `$4218` raw (C3/0A99) and never look at the map. The soft reset is the raw word,
C2/851B `CMP #3030`. The naming screen takes any new raw press for its prompt (C2/E209) and raw Start to accept (C2/E224); the
menus' own Confirm, Cancel and pages go through the masks (menu2_config_toggles.md).

## Differences this reading found that no button map causes

Read in the code on both sides, not measured; each exists with the factory map.

- C2/2408: Confirm on an entrance whose destination is 1FF starts a world script; the port asks for a destination below 1F0.
  (Ported on its own branch: ow_event_cells.md sec. 6.)
- ~~The fight's pad latch and its window side ran in the port from the fight's first frame~~ **ported 2026-12-23.** C1/0000's
  CD/0000 puts the fight's NMI in (D1/F1D7), and while `$7E` = 0 that NMI is CD/09F1: no C2/8002, no CD/0340, no CD/092F. The
  buttons are deaf from there to the band's arm (CD:039D). Measured with GATO, a different key on each frame: the field's latch
  hears the last key on f222, the fight's the first on f279, 56 frames between. What a press there did in the port: Party moved
  the windows to the other side (`$CA21` / `$EC`), and stayed so for the fight; L+R+Select+Start reset the game; the presses in
  `$EE` are wiped at f357 on both sides before a menu reads them, so no command changed. From the arm on `$F0`-`$F8`, `$CC97`-
  `$CC9B`, `$EE`, `$CA21`, `$CA23` are the cartridge's on every frame: CD/0953's older word was already `padF8Prev`.
  Party held, or pressed and let go, as the stretch begins stands in `$F8` to its end, so CD/092F moves the side on f279, once
  (`$CA23`, its key latch): the NMI comes before the main thread's band seed CD/0507, whose `$CA1E` = FF makes CD/0935 leave. The
  port seeded the band first: the side moved when the band was up (f293) with the button still down, and never with it let go
  (`side`, `tap`, and `side2`, `tap2` from the top; L, R and nothing held move nothing). Fixed 2026-12-24. (The arm
  itself moves a frame with the price of the song's upload when a drive does not seed the SPC: a handshake's timing.)
  `python tools/start_pause_cmp.py fight --drive wake`.
- ~~The soft reset where the cartridge ignores it~~ **ported 2026-12-23**: reset.md, "Who hears the soft reset".
- The menu's own NMI decodes no `$F6` (C2/8487 calls C2/84EC alone); the port decodes it there too. Nothing reads it then.

## Measured

`python tools/button_map_cmp.py field|world|fight` drives both sides with the factory's map, with A and B changed over, and with
none of the eight uses on its own button. The map comes from a battery save (record 0's copy reaches `$2993` as the game loads
it, on both sides) or from the Config screen itself; for the boxes and the fight it is written in WRAM.

- Field (Dash, Menu, Cancel, Party, Party with Menu, Confirm in a box and on a choice, the box's side) and overworld (Menu,
  Party, Map, Cancel, an entrance, the Epoch's boarding, its time gauge with the pages and a journey): 0 frames differ in the
  bytes watched.
- Fight (Confirm, Cancel, Menu on a target and on the command row, both pages, the windows' side, L and R held): the same
  changes in the same order, each within one menu pass (four frames). The offset is there with the factory's map as well.
- Not measured: the pterodactyl, CD/01F2's message cut short, and the script ops that read the pad (30, 31, 34-39, 3B-44) under
  another map.

Checks: `button-map-on-the-field-vs-rule-cartridge`, `button-map-on-the-overworld-vs-rule-cartridge`,
`button-map-in-a-fight-vs-rule-cartridge`.
