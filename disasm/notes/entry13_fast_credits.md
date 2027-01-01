# `$C3` entry 13 (`FF 2D`): the developers' room's ending -- the fast credits and "The End"

2026-12-23. Issue #36. The ending of a Lavos beaten below storyline 27 (`endings_inventory.md` sec. 2): the player walks the
developers' rooms (17B and its nine exits), and in 157 (scene 343) the fifth talk opens the last box: "... since you blew
through the game so fast, we have adjusted the credits to suit your style!" Then `FF 2D`. The port held there
(`overlay not ported: holding`); it plays the stage since this note.

Code: `src/core/stages/seq_entry13.c` (logic), `src/core/stages/seq_entry13pic.c` (the setup's picture). The host opens it as one of the ending's
entries (`CtEndingStage*`, `src/core/stages/seq_ending.c`), so no host file has a branch for it.

Listings: the overlay is C3:1313 decompressed to `$7E:3000`; `python tools/wdis.py <that WRAM> <addr> <len> <m> <x>`.

## 1. Who calls it

Scene 343, script 61, obj0 @0005: `16 77 1F 00 0A` (`$7F0077` = 1F) / `E3 00` / `BB 01` / `F0 04` / `FF 2D`. `$0384` = 2D: bit 5,
so the common init resets no sound driver (30E9) and the stage's NMI starts no song while it is set (09AB).

## 2. The setup, `$7E:8EA8` (entry 12's `$7E:8E95` joins it at `$8EBE`)

| code | what |
|---|---|
| 8EA8-8EB2 | `$1E00` = F6, `$1E01` = 01, `$377E`: the mailbox straight to the ports |
| 8EB5 | `INC $AD`: the rolling text takes a line a frame and scrolls 8 px a frame (`$9E7B` / `$9ED6`) |
| 8EB8 | page B r0 = FFF9: the stars' speed (no script runs on page B; the stage uses its registers alone) |
| 8EBE | `$5777`, the 128 stars, A = F6 and the carry set: what `$377E`'s `CMP $2140` left |
| 8EC1 | FD/FFEE: the colour animations off |
| 8EC5-8F7D | the picture's loads (sec. 3) |
| 8F80 | `$038C` = 1: HDMA channel 0 |
| 8F8B | `$5640`: `$582E` = 0080, every star with the near ones' attributes (its `$0A20` is written over next) |
| 8F8E-8F94 | page A = `$93E3`, its first visit |
| 8F99 | `$9F23` = `$9F28` = 12: the two `STA $2110` of the text's hook `$9EFC` become `$2112`, BG3's scroll |
| 8FA2-8FD2 | the layers (sec. 3) |
| 8FD8 | `$4A` = AB1A, the text; `$48` = FFE0 |
| 8FE4 | `$375F` with A = 1B: song 1B, `$0389` = `$038A` = 1B |

Its cost, `$7E:8EA8` -> `$7E:300D` in place on the oracle under the rule: **1,154,284 master cycles**, 67,712 of them from the song's
`JSR $375F` on. The stage's first NMI is 22 frames after the frame before the op.

`$0396` (the soft reset's lock) stays 0 through the stage; the ending's other entries set it.

## 3. The picture

Mode 1, TM = 14 (BG3 and the sprites), then 15 with BG1 when "The End" comes; CGADSUB 84.

| where | what |
|---|---|
| `$7E:2020` | palettes, table `$A8` (`$36AA`); `$2120` table `$39`, the stars'; `$2000-$2006` = 0000 77BD 4631 1CE7 (`$8CB2`) |
| VRAM `$6000` | packet `$D5` |
| VRAM `$4600` | packet `$33`, the stars' tiles (as `FF 2E`'s `$8BAF`) |
| VRAM `$4000` | packet `$AE`, its first $200 bytes (`$0306` written over) |
| VRAM `$5000` | packet `$8D`, "The End" |
| VRAM `$4800` | the text's map: the low bytes the byte at `$7E:350B`, the high ones `$7E:9E7A`'s (20) |
| HDMA 0 | the table `$7E:9023` |
| registers | BG1 scroll 0090 / 0048; BG12NBA 05, BG34NBA 04, BG1SC 60, BG3SC 48 |

## 4. Page A's script, `$93E3`

    93E3  tasks 3749, 579B (the stars), 37FA (the object slots); hooks 380B, 3843, 8C05, 388B; B r1 = B r2 = 0
    9403  task 347A (the fade in, a step every 4 frames); 60 frames
    940B  task 9E7B, hook 9EFC: the names from $AB1A to their `\`, which raises $6A
    9411  call 996F, yield, again -- 996F sets the IP to 9415 (+ 2) once $6A is up
    9417  B r0 = FFFE; sound 81 80; $2133 = 0; $212C = 15; call 9FA9 (colour animation $0520: "The End" from white); 256 frames
    942F  task 9897; sounds F0, 81 / 80, F6
    9441  $0396 = 0, $0384 = 0, $038A = 3: C3/09A4 posts song 3; a jump to itself

**Task `$9897` -> `$98AC`: the stars drift.** `$58` / `$5A` / `$5C` count down the frames of page B's r1 / r2 / r0; at 0 `$98E3` draws the
next: X = (C3/02DD & 7) - 4, the speed, and A = (C3/02DD & 3FF) + 1, its frames. If all three are 0, r0 becomes 1. C3/02DD runs with
a 16-bit A here: it also reads OAM data (`$2138`, which moves the OAM address) and STAT77 (`$213E`), so the draws need the picture
(`CtSeqRng02DD16`, shared with entry 6). The dispatcher (398F `LDA $0950,X / JSR ($0950,X)`) enters a task with A = its own address, X
= its slot and the carry clear.

## 5. Measured

The states are forced: the recipe `lg_dev_room_talks_done` puts the lead in 157 by `--teleport` and sets `$7F0077` = 1F;
`lg_dev_room_ff2d_handoff` is the frame before the op. They grade the box, the op and the stage, not the way there.

- `ct.exe --racepiccmp` from the hand-off: **2600 frames, 0 px**; VRAM, CGRAM, OAM, the registers and HDMA equal on every one.
  Frame 557's WRAM differs: the cartridge is sampled inside the script's sound posts (942F-943C), which wait on the SPC inside
  the NMI; the pictures there and after are equal, and it is the only frame whose WRAM differs (outside $0100-$06FF and
  $1E00-$1FFF, which the comparison leaves out). `$0384` goes to 0 by f558 on both sides.
- The port from the room itself, the same pad: the op at its f281 (the cartridge's f280), 20 black frames; f305, 310, 315, 320,
  330, 500, 600, 900, 1500 and 2500 against the cartridge's frame + 1: 0 px each.
- A hand-off on a frame whose NMI sends the room's animated tiles leaves 80-99 words of VRAM `$4E05..` apart: the field's, one
  more upload before the jump. The stage does not show them.

Checks: `ending-ff2d-picture-native-vs-oracle`, `ending-ff2d-plays-to-the-end-in-the-port-vs-oracle`.

## 6. The sound and the sides (PR #428's review, 2026-12-23)

**The opening's posts.** The setup opens on `F6 01` ($7E:8EA8-8EB2) and closes on song 1B ($8FE4 `JSR $375F`). On the cartridge the
op is on f280, the F6 on f297 line 138 (`$2140 = F6 at 7E/379B`) and the song on f300 line 147. The port flushed both as the stage
opened: the song came 19 frames early, over the black frames. Now `stageOpenSpcLead` runs the overlay's lead for this entry too
(the F6 stands where the others' driver reset does: the init's $30E9 skips that for bit 5), and the song waits with the setup's
last NMI's posts (`g_ctRaceOpenNmi`), sent as the black frames run out. By the two sound processors' cycle counts at the stores
the F6 is 75 cycles off and the song 5,307 (0.3 frame); the script's five posts after them are within 0.1 frame. Check
`ending-ff2d-sounds-on-their-frames-vs-cartridge`.

**The widescreen (a mod).** BG1 ("The End") and BG3 (the names) are one screen wide (`$07` = 60, `$09` = 48, mode 1) and wrapped into
the sides: 1,181 px at f700. They stay out of the sides, as the other endings' mode-4 text does; the stars are sprites, which
the sides do not show. Check `options-widescreen-ff2d-names-and-the-end-stand-once`.

**`$0384` is the overlay's after the jump.** C3/0038 stores it once; the scripts clear it (here at 9445). The host wrote the
operand back every frame. Here nothing was lost (9445 and 9449 run in one visit, before the frame's C3/09A4), but FF 2E's last
song never came: the port posted four songs on the way from Leene's
Square, the cartridge five (song 7 on f17266; the port now on f17265). Check `ending-ff2e-last-song-posted-vs-cartridge`;
`sequence_table.md`, `$9303` / `$9310`.

## Open

- The walk itself, from Lavos to the fifth talk, has not been played on either side (`endings_inventory.md` sec. 9, order 2).
- Entry 12 (`$7E:8E95`: r0 = FFFE, `$2133` = 1, `$9EE3` = B0): no call site found, not ported.
- Heard, the sound was not compared: only the commands and when they are sent.
- ~~The soft reset from this screen (and from every native stage) came back to the room instead of the title~~ ported
  2026-12-23: reset.md, "Who hears the soft reset".