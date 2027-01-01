# The Epoch on the overworld: classes $309E, $42DD, $495E and the lead's modules (2026-10-16)

ROADMAP G1a item 3. Port: `src/core/world/world.c` (obBoardManager, obLeadModule, obEpoch, obEpochShadow, folBoard,
owVehicleLeave) and the host's switch in `src/app/field.c` (`owVehicleModule`). Check: `ow-epoch-boarding-and-liftoff-vs-oracle`
(`tools/epoch_board_cmp.py`).

## 1. The state

| Byte | Meaning |
|---|---|
| `$027E` | The lead's MODULE: C2/3404's table C2:342D. 0 on foot (3439), 1 nothing (3479), 2 riding the Epoch (346D: `$0283 = $0290`, `$0285 = $0292`, no tick: the party is not drawn), 3 riding vehicle B (347B), 4 boarding (3489), 5 stepping out (349B). Saved (`$027E-$027F`, menu.c CT_SAVE_RECS). |
| `$027F` | `$027E` as the boarding manager last saw it (C2/30B5). The lead (C2/340E) and the followers (C2/3AF1) zero their phase when the two differ. |
| `$028F` | Which vehicle: 2 = the Epoch, 3 = vehicle B. |
| `$0290/$0292` | The Epoch's position (pixels). `$0294`: bits 0-1 members aboard, 2/3 the time-gauge script's flags, 4 in the time gauge, 5 WINGS, 6 riding, 7 present. `$029F` (word) the world it is parked on. |
| `$029A/$029C/$029E` | Vehicle B, the same layout; only on loc 1F3 (C2/315E `CPX #01F3`). |
| `$1BEF` | The Epoch is aloft (the shadow's pose). |

Every world's bootstrap spawns the three classes behind `27 94 02 80 10 / 24 9F 02 <world> 0B / 35 DD 42 / 35 5E 49 /
35 9E 30` (world 1's at `$7F:04C0`; ROM C3:8C23 and the other worlds'): only when the Epoch is present and parked on this world.

## 2. Boarding (class $309E, C2/309E)

Runs only with `$027C` 0 or 1 and `$0280 = 0`; `$027F = $027E`; then by module (C2:30C1):

- 0 (C2/30CD): A (`$00F8 & 0080`), the Epoch present on this world and the lead's box C2:324C `{8,8,8,8}` overlapping the
  Epoch's C2:3254 `{0,0,0,8}` (C2/2345: per axis the 16-bit `SBC` of the distance and both extents, `BMI` = overlap) ->
  `$028F = 2`, `$027E = 4`, `$1B58/$1B59 = 0`, `$1B32/34/36 = FFFF`, `$1B44 = $0282 = 0`. Storyline D2 (`$1BA6`) spawns
  script C2:31A8 instead (`$027C = 7`). Vehicle B the same on 1F3 with box C2:325C.
- 2 / 3: the vehicle's bit 6 clear -> 5 (it landed).
- 4 (C2/31D0): the party's size (members of `$2980-$2982` without bit 7) equal to `$0294 & 3` -> 2 (3 for B).
- 5 (C2/321C): `$0294 & 3` back to 0 -> `$027E = $028F = 0`.

The lead in module 4 (C2/37BD-391A): aim at the vehicle (`+2A/+2C`), walk the column at 1 px a frame (C2/066C on BG1 and
BG2), then the row (C2/0568), the walk pose C2/3953; on the frame it stands on the vehicle `$0294 + 1` (C2/3AB1) and it hides
(phase 3: no tick). The followers (C2/3B6A, 3DE5-3EDF): C2/3F94 aims at `$0283 & FFF8`, then the trail-walk's own path
(C2/3FA7, 3FBC, 4125, 40E4, 4184); exactly on the lead -> aboard and hidden. In module 5 every member steps onto the vehicle's
spot and counts `$0294` down every frame (C2/34AD / 3B8E); the lead also takes `$0104 = 1` and C2/3ACB's cells, and the
frame after, back in module 0, its init C2/34F8 (the host re-seeds its mover there: field.c, `CtWorldLeadReinit`).

## 3. The Epoch (class $42DD, states C2:42E6)

| State | Address | What it does |
|---|---|---|
| 0 | 42F8 | Placed on `$0290/$0292`. Parked (bit 6 clear): state 1, attr A0, facing 1, pose 18 (wings) / 2D. Riding: state 3, attr B0, facing `$0104 & 3`, `$1BEF = 1`, bits 2-3 cleared, pose C2/48A9, the map properties C2/39D5 + 4A58. In the time gauge (bit 4): state 7 with script C2:4B8C (NOT PORTED). |
| 1 | 43CB | Parked; when `$027E = 2`: bit 6. No wings: `$0294` bit 4, `$027C = 8`, state 6 (the time gauge at once). Wings: state 2, the song 13 (C2/4A2A), velocity Y = -0.5, `+26 = 30`, pose 19. |
| 2 | 443C | The lift-off: attr B0 at `+3 = 8`; 0x30 frames of C2/0F38. Then storyline D3 (`$1BA6`): `$027C = 7` and script C2:4A9B (the Black Omen; it enters loc 1DD), else state 3: pose, song, `$1BEF = 1`, y + 18. |
| 3 | 44B7 | In the air, `$027C = 1` only. `$00F8`: A (0x80) -> the time-gauge script C2:4C8F when bit 3 is set, else LAND if the six properties under it are clear (`& 0707`), not onto vehicle B (C2/4917) and outside the world's forbidden rectangle (C6/E797, the table C6:E7BA: 1F0 cells x 41-71 y 64-7E, 1F1 x 60-6D y 76-7E, 1F3 x 00-0D y 00-33, 1F4 x 00-1F y 60-7E); 0x01 the time gauge (`$027C = 8`, state 6); 0x40 `$027C = 5` (the menu); 0x04 `$027C = 6` (NOT PORTED); the d-pad: velocity C2:4899 (2 px a frame), the next cell C2/3A56 + 3A8F, its properties, state 4. |
| 4 | 4675 | The step: C2/0F38, both layers scrolled by the velocity (C2/0568 / 066C), `$1BF1/$1BF3`, `$0290/$0292`; at the target state 3 (`STA $0002,X` 16 bits). |
| 5 | 46E2 | Landing: 0x31 frames down at half a pixel (attr A0 at `+3 = 20`); bit 6 cleared -> state 0 (parked), pose 18. The region's song C2/2F4E on the way in. |
| 6 / 7 | 4728 / 4823 | The time gauge's result and its script run (NOT PORTED). |
| 8 | 4888 | Back to 0 once `$027E = 5`. |

The shadow (class $495E): only on the Epoch's world (else SEC); every frame pose 4E at y - 18, or with wings and aloft
pose 1F at y + 18.

## 4. Graded

`tools/epoch_board_cmp.py` (Jackie's ch24), five checks:

- `ow-epoch-boarding-and-liftoff-vs-oracle` (A once on the parked Epoch): every change of `$027C $027E $0294` and the
  Epoch's state, counted from the frame `$027E` leaves 0, equal on both sides (+0 4, +1 A2, +2 module 2, +3 bit 6 and state
  2, +51 `$027C = 7`, +70 `$027C = 2`); the lift-off picture and the fade into 1DD 0 px apart (P+2; the era placard masked:
  the port loads the battery save at another frame, so its counter `$1BF7` starts lower).
- `ow-black-omen-rising-vs-oracle` (`--omen`, sec. 6): five pictures of the rising, 0 px.
- `ow-epoch-flight-vs-oracle` (`--flight`): past the rising to the free flight (the cartridge's f3073), Right 40 frames, Down
  16, A: 56 changes of `$027C $027E $0294`, `$0290/$0292` and the state equal from the first step; four pictures 0 px.
- `ow-epoch-over-the-map-edges-vs-oracle` (`--edges`): the same flight, Right 300 frames and Down 400, over the map's side
  edge (`$600`, the cartridge's f3334) and its bottom one (`$400`, f3766): `$20-$2B` and `$0290/$0292` equal on 766 frames,
  62 pictures round the crossings 0 px.
- `ow-epoch-landing-vs-oracle` (`--land`, A every 32 frames): the landing, the party out, aboard again, the lift-off, twice:
  15 changes equal; four pictures 0 px and one pinned (below).

The port's world runs a few frames apart from the cartridge's after the field scenes in between (1DD, 06B, 1DD): 358 frames
behind at the flight with the boarding A 360 behind. The world's entry from 1DD takes the port 72 frames to free roam against
the cartridge's 71 (the location-load clock, ROADMAP F1), so 1F6's sea palette row (row 2, a step every 10 frames, on the
world's own clock) steps one frame later against the vehicle's events: the landing check's port f3510 differs on the sea only.

## 5. Open

- The time gauge (`$027C = 8`, states 6/7, script C2:4B8C / 4C8F), `$027C = 6`, vehicle B's ride (module 3) beyond boarding.
- A `--loadwram` of the user's flying capture (saves/epoch_re/epoch_user.state) runs the ROM's bootstrap with
  `CT_OWSEEDBOOT=1`, but the host enters the world at its default cell, not the Epoch's, so the craft is off screen.
- In loc 1DD (the cockpit) the party in the canopy is drawn with the wrong tiles (a field-side picture item).

## 6. The Black Omen's rising (1F6, script `$7F:0632`)

After the first flight's scene (loc 1DD), 1F6 comes back with the camera cells zeroed and the script:

- `3D 44` (the song), `13 41 00 15` (TM = BG1 + BG3 + OBJ), `13 42 00 12` (TS = BG2 + OBJ), `13 45 00 02` (CGWSEL: the sub
  screen), `13 46 00 04` (CGADSUB: add, BG3 only).
- `13 08 00 6C / 34 FC 7A / 03 ...` and `13 08 00 0F / 34 20 7B / 03 ...`: C2/7AFC and C2/7B20 decompress (C3/0002) the
  packets C6:FE20[`$08`] and C6:FF40[`$08`] into `$7F:9000`; op 0x03 sends each to VRAM.
- `34 56 7C / 34 97 7C`: HDMA channel 1 (DMAP 42: indirect, two writes, to `$210F` BG2HOFS) from `$7E:8A35` and channel 2
  (to `$2110` BG2VOFS) from `$7E:8A42`, both `F0 <p1> F0 <p2> 00`, `$4A |= 06`; the line buffers `$8B56`-`$8FB5` and
  `$9176`-`$95D5` zeroed. The NMI (C2/02B2-02DE) copies `$8A21/$8A23` into the first table's pointers, `$8A25/$8A27` into
  the second's.
- Two children (`$7F:084E`, `$086F`) each frame: `+22 + 1` (the amplitude), C2/7CD8 / C2/7D5E -- `+26 + 1`; the even step
  points the table at buffer A and copies buffer B shifted one line into it, the odd step the other way; the newest line (the
  buffer's last word) = sign(sine(`+24 += 10`)) x ((|sine| x `+22`) >> 8), C2/225E's table at C0/F900.

So the silhouette is BG3 (its own colours dark) ADDED to the sub screen, which is BG2 drawn with a per-line wave: the sea
seen through a rippling shape. The port's composer had the sub screen fixed as "the main screen under BG3" (TS = 13 in every
world before); it now builds the sub screen of `$0042` when it differs (world_pic.c owComposeSub) and reads BG2's scroll per
line from an indirect HDMA channel (owHdmaWordAt; screen row y takes the table's unit y -- corrected 2026-10-18, see
ocean_palace_aftermath.md sec. 2.1: the first reading, "entry 9 first on line 9", compared the trace with the buffer one step
older, which a wave that moves a line a frame cannot tell from a one-line shift; the check now grades port f + 361, the
world's P + 1). The channels' programming is kept as the natives write it (world.c CtWorldHdmaSet; window 1's C6/E241 sets
channel 2 to WH1, the rising to BG2VOFS). Before, the six natives were skipped and the port crashed on the BG3 tile 0x3FF the
unloaded VRAM held (owFrameMapFill wraps the VRAM address at 64 KB, as the PPU does).

## 7. Vehicle B, the Dactyls (loc 1F3, 65,000,000 B.C.) -- 2026-10-16

Record `$029A/$029C` (position), `$029E` (bits 0-1 aboard, 5 landing, 6 riding, 7 present), `$1BF0` aloft; the followers'
places `$02A6/$02A8` (slot 1) and `$02AA/$02AC` (slot 2). Boarded through the boarding manager's vehicle-B arm (C2/315E, loc
1F3, box C2:325C), the lead's module 4 / 3 and the followers' (sec. 2). Port: world.c obDactyl, obDactylShadow, obDactylMate,
obDactylMateShadow. Check `ow-dactyl-ride-vs-oracle` (`tools/epoch_board_cmp.py --dactyl`, Jackie's ch17 at the Tyrano Lair).

- **The lead's Dactyl** `$4CC5` (C2:4CCE): 0 placed (parked: pose 24, attr A8; riding: pose C2:5047[1], attr B8), 1 parked
  until `$027E = 3`, then bit 6 and 2 the lift-off (0x30 frames up at half a pixel, attr B8 at 8; then pose 25, `$1BF0 = 1`,
  y + 18), 3 the pad: X `$027C = 5`, Select (04) `$027C = 6`, the d-pad (C2:5037's 2 px, pose C2:5047 = `26 25 27 28`; the
  next cell's four corners C2/39D5 -- any `& 3 == 3`, a cliff, refuses the step), A lands when the corners and the row below
  are clear (`& 0707`), the cell is not an entrance (C2/39AE `& 0404`), it is not over the Epoch (C2/48E8) and outside C6/E74E's
  rectangle x 00-0D, y 00-33 -- then 5, the landing (0x31 frames, pose 29, bit 5; at the end bits 5-6 cleared, back to 1).
  4 the step, as the Epoch's (both layers scrolled, `$029A/$029C` kept).
- **Its shadow** `$504B`: C2:508F[`$1BF0`] = {y - 18, pose 4E} on the ground, {y + 18, 1F} aloft.
- **The followers' Dactyls** `$5097` (+24 = the slot): parked under the lead's (no tick), then out and up (slot 1 + 0.5 x,
  slot 2 - 0.5 x, -1 y, 0x30 frames, poses 6F / 74), then the formation: C2/531D's place from C2:543C by the lead's facing
  and the slot (rounded to 8, wrapped), C2/5374's heading (C2/229D through C0:F300, the wrap folded) and 4 x cos / sin
  (C2/2273 / 2277, C0:F800), the facing C0:F700[heading], re-aimed every 4 frames, each axis capped at the distance left
  (C2/528A); when the lead's Dactyl lands (bit 5): in under it in 0x30 frames (C2/53D3: |d| byte-swapped / 30), then parked.
  Their places go to `$02A6-$02AD` every frame (C2/5605). Note C2/51CD's `LDA $0028` is absolute: the BG2 scroll shadow's low
  byte becomes the old facing.
- **Their shadows** `$5494`: under the parked Dactyl, up with them, then on `$02A6-$02AD` + 18 (+ 30 when the world comes up
  with them aloft); in under the lead's on the landing.

Graded: 201 changes of `$027C $027E $029A/$029C $029E $1BF0 $02A6-$02AD` the cartridge's from the boarding, the lift-off, the
flight right and back, the landing and the party out; eight pictures pixel for pixel (the lava's four cycling colours set
aside: they turn on the world's clock since the save's load, a frame the port's boot and the cartridge's state do not share).

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/core/world/world.c`; the code keeps the ROM reference and points here.

* **Class $49CF, the Black Omen's marker** (above `obOmenMarker`; an object of the world's, every pass; CLC either way).
  With the party riding (`$027E` = 2) and no time gauge (`$0294` bit 4), the Epoch's box (C2:4946 at $0290/$0292) against
  the Omen's (C2:4956 at $02A2/$02A4), C2/2345: inside, `$0294` |= 08 (A lands on it: C2/4510's arm, the Omen's entry
  C2/4C8F), `$1B58` = 4C (its name) and `$0282` |= 02; outside, the three cleared. MEASURED, the ending's route (e01):
  the cartridge flew in at f3453 and the port, with no handler for the class, never set the bit and flew on.
  With no dump (leg 138, f7600+340): ct_assets.dat held neither the Omen's box nor the name (C6:F28A), so the port named it
  four frames late (f7898, the cartridge f7894), drew no letters and left the box at f7906; both are packed since
  (check `leg-window-omen-marker-with-no-dump-vs-cartridge`).
