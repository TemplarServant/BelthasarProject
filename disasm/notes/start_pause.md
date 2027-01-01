# Start's pause: the field (C0/18D9) and a fight (D1/E80C, CD/3E44)

Start is in no decoded pad bit, so no button map moves it (pad_readers.md): both pauses read the raw press. The overworld has
no reader of Start; the menus' and the race's own uses of it are elsewhere.

## The field: C0/18D9

The head of `Field_PauseAndMenuInput`, called once a pass by the main loop (C0/00A1), ahead of the Party and Menu polls:

```
18D9 LDA $00F0 / BIT #01 / BEQ 1916      a new raw Start
18E0 LDA $11 / BNE 1916 ; LDA $1F / BEQ 1916     $0111 = 0, $011F != 0
18E8 LDA $19 / STA $1A / LSR / STA $19   half the brightness, the old one kept in $011A
18EF LDA #FF / STA $0407                 the play clock stops (C2/85AE)
18F4 JSR EC60                            a frame's wait
18F7 LDA $00F0 / BIT #01 / BNE 190F      Start again: out
18FE $19 = $1A >> 1 ; JSL FD/C2C1 ; STZ $53 ; BRA 18F4
190F $19 = $1A / STZ $0407               and on into 1916 and 1920
```

The CPU is inside this loop, so nothing else of the main loop runs: scripts, movers, boxes, choices, fades, the picture's
animations and the `$01F8` rolls stand. The NMI goes on (the pad, `$0158`, the pages it uploads) and so does the SPC: no command
is posted, and the music plays on at its volume.

Consequences, each measured on the rule's cartridge:

| Start is pressed | what happens |
|---|---|
| standing, walking | pauses; a direction held as it ends walks at once |
| while a box writes its text, control free | pauses; the text goes on from the same letter; Confirm pressed inside is lost |
| in a scene that holds the control (`$011F` = 0), its boxes and choices included | nothing |
| during an exit's fade (`$0117` bit 7) | pauses at half of the brightness the fade has reached, and the fade goes on after it |
| on the exit's black frame | pauses on black: C0/00A1's poll comes before C0/0C76 commits the load |
| during the load and its fade in (C0/2848), the menus, a gate warp | nothing: the CPU is outside the main loop |

`$0151` keeps the Start that began the pause, not the one that ended it: C0/0097-009F had run already in that pass.

Port: `src/app/field_flow.c` fieldPauseInput. The paused frames are the held ones the menus' fades use (`fieldHeld`, menuPhase
MENU_PHASE_PAUSE); on an exit's black frame `src/app/field.c` takes the commit after the poll (`exitDue`).

## A fight: D1/E80C and CD/3E44

The NMI's tail toggles the pause byte; the main thread meets it in its frame wait.

```
E80C $7E = 1, else STZ $CD03             the fight's NMI is on (CD/0399)
E812 $CD27 & 20 or $CE16 != 0 -> STZ $CD02 / STZ $CD03
E81E $4219 & 10 = 0 -> STZ $CD03         raw Start, held
E826 $CD03 = 0 -> $CD02 = ($CD02 + 1) & 1, $CD03 = 1
```

- `$CD27` is `$2989` as D1/F27F copied it at the boot; bit 5 is a demo fight, whose any button resets instead (CF/E6D9).
- `$CE16` is FF from the boot (D1/F28B) until the windows are up (CD/05F8), so Start does nothing before that.

CD/3E44, called by the wait CD/3E7D and by CD/04A6: with `$CD02` set it posts `F5 F5` (the SPC fades the music out), sets `$0407` =
F5 and spins until `$CD02` is 0; then `STZ $0407`, posts `F5 00` (the music comes back) and returns to the wait it was in.

Meanwhile the NMI: CD/08B2 skips C1/0009; CD/0902-0921 writes `$BB00 >> 1` to `$2100`, latches the pad (C2/8002, CD/0340) and returns, so the
scrolls, the fades, the effect programs, the uploads and the compose stand; D1/E7DE skips the scroll step and `$7C`. The
gauges, the commands and the blow are the main thread's. CD/0340 goes on ORing presses into `$EE`: a cursor press made in the
pause acts on the frame it ends.

The pause begins at the END of an NMI's service, so that frame's service is whole (a damage number takes its step) and the
main loop's iteration it owes runs on the frame the pause ends.

Port: `src/core/battle/battle.c` battlePauseFrame. battleTickBody ends at the compose, the service's last step; battleTickMain is the main
loop's iteration, held back by the press's frame and run by the one that ends the pause. In an action the script is still
ticked with the service half, so it is one step ahead of the cartridge's while the pause stands; nothing on the screen shows it.

## Under the mods (2026-12-24)

The widescreen and the frames between are the port's own, so nothing of this is in the ROM: the rule is that the pause holds what
they add as it holds the rest. Three things did not stand:

- an object only the widescreen's sides (or the display's extra lines) show has its own animation clock, which ran on
  (`fieldWideLatchFrame`, `fieldTallObjsFill`: held with the loop now);
- the frames between place the camera and the figures a fraction behind the drawn frame, and slid on for five frames after
  Start (`hostPauseHold` in src/app/field.c keeps the places of the pause's first frame);
- a fight's sides took `$2100` twice, a quarter of the light beside the view's half; any fade of a fight had it.

`python tools/pause_mods_check.py`: the picture at three moments of every frame's slot, 4x, and the wide picture. One picture in
every pause, half brightness in the sides. The extra lines' hold is read in the code, not measured.

## Measured

`python tools/start_pause_cmp.py field|fight`: every watched byte on every frame and every picture compared, 0 differ (walking,
a box's text, a scene in control, an exit's fade and its black frame; a fight's command row, a blow, Start held down, Start
pressed over and over from the boot, a demo's flag, the victory's cheer and boxes). The field's sound also matched sample for sample on a playthrough state
(25_sanctum_switches), and the pictures there and on 20_forest_fights, with animated colours included.

Checks: `start-pause-on-the-field-vs-rule-cartridge`, `start-pause-in-a-fight-vs-rule-cartridge`.

Not reproduced or not looked at: Start on the very frame a scripted scene change is armed (one frame wide); the developer keys in the
pause (D1/E84B, E86A behind CD/3FFF, 00 in the ROM).

## The fight's pictures need the state's VRAM (2026-12-24)

`start_pause_cmp.py` seeded the port with the state's WRAM alone. While the windows came up (f280 to f292) the port drew Lucca and
the cartridge drew scraps, 565 px a frame (box 119-150, 129-159). It was the test's: the party is poked into GATO's state, whose VRAM
holds other tiles at her seat, and the cartridge shows them until CF/E3F8 ships hers. With the VRAM seeded as well (the port then
draws from the image, as in the game) every picture from f262 to f301 is the same. A fight the game itself begins has no such
difference: the forest's in the route's leg 20 (f1055), the leg's pad on both sides, 17 pictures from f1048 to f1090, 0 px. The same
cause as the corpse of `battle_death_dissolve_order.md`.
