# The overworld AMBIENT-OBJECT script VM (birds/smoke/boat) -- RE'd + ported + EXACT

Validated: `ct.exe <rom> --checkowobj saves/ow_w0.state` -> **40,740 fields over 300 frames,
0 mismatches, 3 bird deaths matched to the exact frame**. Port: world.c CtWorldAmbientFrame
(runs in place over the wram view; objects + the $7F:0400 script blob packed in T_WORLD fmt 2).
RE method: 5-agent workflow (4 decoders + adversarial script-walk verifier; 100% stream
coverage, 0 misalignments, 7 extra ops pinned by the walk).

## The VM (handler C2/0F63)
Object blocks 0x40 bytes at $0B30-$1B30 (the SAME blocks as the player/system objects; ~60
general slots from $0C30, 4 priority slots at $0B30). Dispatcher: op = blob[[B+$07]] (bank
[B+$09], the blob at $7F:0400+); JSR (C2:0F91 + op*2); returned A: 0 = yield (re-run next
frame), else advance A bytes; [B+$32] is ZEROED on every advance (one-shot gates live there).

## Opcode map (script-relevant subset; full table C2:0F91, 0x53 entries)
- 00 reset state (keeps +07/+09 script ptr + +0A wait) | 01/02 flags-subfield writes to +0F
- 04 spawn NATIVE sprite child (handler C2/1DD4; params -> B+32..37) -- smoke puffs etc
- 05 queue transition command ($0100 block + $027C=2) | 07 plot tile byte into map buffer
- 08 register sub-script ptr by area id ($1B3B/$1B3D/$1B3F/$1B41 vs $7E:2980-2982; id 7 = always)
- 09/43 spawn VM clone child (general/priority slots; MVN-inherits +05..+3F, new script ptr)
- 0A clear block byte | 0D set block byte | 0E |= mask | 0F &= ~mask | 10 zero abs WRAM | 11 inc abs
- 1A jump abs (operand = target-1!) | 1B DJNZ block byte, rel8 from the opcode byte
- 22/23/25 branch rel8 if WRAM byte ==0 / !=0 / ==imm | 26/27 if (byte & mask) !=0 / ==0
- 28 spawn NATIVE child (C2/20A2) | 2C teleport (posX,posY) | 2E/2F set 16.16 velX/velY
- 30 set anim sequence (B+0B = C3:E000[id*2], bank C3 -- the anim sub-VM bytecode)
- 31 n: MOVE+ANIMATE n frames (pos += vel 16.16 via C2/0F38, world wrap C2/1CB8 x<0x600
  y&=0x3FF, anim tick C2/0E1D, yield) -- THE bird integrator ('31 01' = 1 px-step per loop)
- 32 n: CAMERA PAN at the object's velocity for n frames (BG1/2/3 scroll shadows; flag-gated
  BG3) -- the coastal script's auto-pan (currently parked)
- 34 call native C2 routine: 78A1 = ON-SCREEN TEST -> $00 (margin +16px; view 288x272;
  pos - BG2HOFS/BG2VOFS, torus) -- the bird life gate; others (75xx/7Bxx) effects/etc
- 36/37 gosub/return (ONE slot, B+$05) | 38 n wait (no anim; n=0 parks) | 39 n wait + anim tick
  ('39 00' = parked forever; '39 01/1A' = bob-in-place loop -- the coastal boat & sparkle)
- 3F/40 fly to absolute X/Y: one-shot gate B+$32, auto-negate vel toward target (C2/1C84),
  auto-pick anim from 2 operand ids, integrate+wrap+anim per frame until pos == target EXACTLY
- 4C branch rel8 if WRAM byte < imm | 52 DIE (TDC/SEC -> the outer loop frees the block)

## The 1000 AD cast (snapshot in T_WORLD fmt 2)
5x bird A @0E81 ('31 01 / 34 A1 78 / 23 00 00 EB / 52': drift 1 step/frame while on-screen,
die when off), 2x bird B @0E8B (gosub'd wait loop), **2x coastal BOAT @0E04** (+0F=B4, parked
'39 01/1A' bob loop; a 32x32 2-frame ship, OBJ palette 2, tiles 20/22/40/42 <-> 2C/2E/4C/4E; one
docked at the Truce pier world (496,336), one south at (400,960) -- NOT smoke, that was a wrong
guess from the '39' park), **water SPARKLE @06BA** (+0F=B6, '39 00' park; a 16x16 twinkle, tiles
68/6A/6C -- NOT a boat, also a wrong early guess), west-edge @069E (frame counter loop INC $1BF7).
Registered fly-by scripts (0ECA/0F07/0F44/...) = per-region bird behaviors consumed by a native
spawner (UNPORTED -- birds deplete as they die; respawn system is the next layer).
The boat is RENDERED (host_world.c worldCompose, +0F==0xB4 -> CT_ASSET_WORLDSPR id 2, frame from the
+3E anim counter); sprite captured navigation-free by ct.exe --owboat (anim sub-VM bytecode in
bank C3 + resident OBJ VRAM). Sparkle/west-edge visuals still unported.

## Port approximations (positions/deaths are EXACT; visuals approximated)
- ~~The anim sub-VM (C2/0E1D, C3:E000 bytecode) -> a flap counter (B+$3E spare byte)~~
  **PORTED 2026-08-15.** The interpreter is C2/0E1D: build a long pointer from the object's own
  +0B/+0C (script) and +0D (bank), fetch the opcode, `JSR ($0E4A,X)`, and use the handler's RETURN
  VALUE as the byte-length to ADVANCE -- a returned **0 parks** the pointer on that opcode (that is
  how a frame is held), and the advanced pointer is written back to +0B on exit. The eight handlers:
  | op | addr | len | effect |
  |----|------|-----|--------|
  | 0 | 0E5A | 2 | object byte at [operand] := 0 |
  | 1 | 0E6B | 2 | object byte at [operand] += 1 |
  | 2 | 0E7E | 2 | object byte at [operand] -= 1 |
  | 3 | 0E91 | *signed operand* | relative JUMP (`BIT #$0080 / ORA #FF00`, then the caller's `CLC/ADC`) |
  | 4 | 0EA3 | 4 | SHOW FRAME: `+0F` bit6 = HOLD (park); else dwell `+0E` loads from operand[3] and parks, later visits DEC and park, the DEC that reaches 0 advances 4. Frame = the 16-bit param at +1 (staged by C2/0B53) |
  | 5 | 0EDC | 2 | WAIT: the same dwell protocol without staging a frame |
  | 6/7 | 0F00/0F35 | — | particle/child spawners; **not reached** by any sequence in this engine, so the port parks instead of guessing |
  Bytecode baked from ROM **$C3:E000..FFFF** (`tools/_gen_owanim.py`) -- the reachable span is
  C3:E14C..FF04 and the live gull/boat objects run scripts at **C3:F0F2 / C3:FA6D**, so a first cut
  that baked only E000..EFFF left them unreadable and the port parked forever. Sequences decode
  cleanly (e.g. `04 frame=E20E dwell=08 / 04 frame=E1FA dwell=08 / 00 zero B+26 / ... / 03 jmp-20`),
  and `+26` is the sequence's own flag around the up-stroke -- state the old counter never had.
  **GRADED**: `--checkowobj` now compares +0B/+0C/+0D/+0E/+26 (124740 fields -> 155925),
  **0 mismatches over 1000 frames**.
- **THE FRAME DESCRIPTOR FORMAT (derived 2026-08-15).** Op 4's 16-bit param is a pointer (bank =
  the object's +0D) to a descriptor. `C2/0B53` is only the ENQUEUE half -- it copies the long
  pointer into a 16-byte draw-list node ($7E:B000, 64 nodes; list head $7E:B500, free-list head
  $7E:B504) and Y-sorts it. The DECODER is **`C2/0D08`**, driven by the drain `C2/0CEA`:
  ```
  +0        u8    N = piece count            (0D12/0D14; 0E03 loops it)
  then N x 4 bytes                           (0DFB: CLC / LDA $55 / ADC #0004)
    +0      s8    dX -> added to the object X (0D82-0D92)
    +1      s8    dY -> added to the object Y (0DA2-0DB2)
    +2..3   u16   OAM word2 template          (0DBE-0DC5)
                  bits0-8  tile name, ADC'd with the object's tile base (+10 & $3FFF)
                  bits9-13 palette/priority -- ZERO in ROM data, ORA'd in from +0F (0D29-0D42)
                  bit14 H-flip, bit15 V-flip
  ```
  Total length = `1 + 4*N`. There is NO per-piece size field: 8x8 vs 16x16 is per-OBJECT (+10 bit14).
  Culling is per piece (screenX+$0F >= $010F, screenY+$0F >= $00EF) and a culled piece still
  advances the read pointer. Output goes to the OAM shadow **$7E:0700** (low table) / **$7E:0900**
  (high table, packed via the 16-byte table at C2/0E0D), DMA'd by C2/0184-01A3.
  Validated on real N>1 data: `C3:E32D` has N=4 (a 2x2 of 16x16 pieces, right column H-flipped),
  length 17, and the next script op starts at exactly `C3:E33E`; the 1-piece block C3:E1FA..E258
  is 19 back-to-back 5-byte descriptors.
  **Consumed by the port**: `CtWorldAnimFrame` (world.c) decodes piece 0 from the pointer the ported
  sub-VM parks on. The gull blit now anchors on the descriptor's own dX/dY -- the captured atlas
  carries a flat (-8,-8) hardcoded by the `--owbirds` writer, so gulls had been drawing up to ~24px
  too low (C3:E6AE -> dy = -32). Pinned by the `owframe:` lines of `ow-compose-render`.
  **The frame INDEX -- CLOSED by pixel identity (2026-08-15).** The atlas order is a CAPTURE
  artifact (`--owbirds` dedups by pixel hash in first-sighting order and writes `k,0,0`;
  `ow_gulls.spr` is additionally a hand-filtered 3-frame subset whose filtering step is unrecorded,
  and `saves/` is gitignored), so no ROM datum maps a descriptor to an atlas slot -- but the PIXELS
  do. `tools/_gen_owgullmap.py` decodes each tile the flap sequence names (`C3:E6A2` -> `0x1CA`,
  `0x1CC`, `0x1CE`) straight out of a live overworld state's VRAM with the gull's own palette
  (attr `0xBA` -> OBJ palette 5) and matches it byte-for-byte against the atlas, **asserting the
  match is unique** (one palette, one slot per tile), so a stale atlas or wrong state fails loudly
  instead of baking a guess. Result (`src/data/ow_gullmap.h`): `1CA -> #1`, `1CC -> #0`, `1CE -> #2`.
  The render now picks the slot of the tile the CURRENT descriptor names. The invented `WING[]`
  cycle's ORDER happened to be right; its CADENCE did not -- the ROM runs
  `1CA(4) -> 1CC(6) -> 1CA(4) -> 1CE(6)` with a **30-tick glide hold** every third mid, which the
  ported sub-VM's dwell reproduces. The `+3E` counter survives only as the fallback for a pointer
  not parked on a frame (mid-wait) or an unmapped tile. Pinned by the `slot=` field of the
  `owframe:` lines (`slot=-1` = unmapped, reported honestly).
  The capture RECIPE that was missing is now recorded in the generator's docstring.
- Native children (04/28) skipped -> no smoke puffs yet.
- op 05 no-op'd; op 32 consumes its timer without panning (parked script only).

## THE CANONICAL BIRD SYSTEM -- fully RE'd (supersedes the section below)
The deep investigation found the real thing: a SPAWNER VM OBJECT (parked at camY+256, the
0E46 loop) runs forever: 5 x { native 754D + native 7598 + op 09 spawn child + wait 12f }
then ~4x240f idle, repeat. The earlier 'no respawn' verdict was an artifact: children born
OFF-SCREEN die the SAME frame (78A1 -> 52), invisible to end-of-frame sampling.
- C2/754D: reposition the spawner to X = (camX & ~7) + 64 + rnd(0..127), Y = camY + 256
  (just below the view) -- the spawn point each bird inherits (op 09 MVN clone).
- C2/7598: launch velocity = ROM table C6:F640[rnd & 15] -- 16 vectors of 16.16 px/f, ALL
  NORTHWARD (0/30/45 deg, 1-2 px/f). 'All birds fly north' IS canonical; variety = the
  random angle/speed/start-x + bursts over time.
- RNG C2/2336: A = ROM[C0:FE00 + $1B30]; $1B30++ (a 256-byte table + free-running index).
- Port: obNative 754D/7598 + obRnd in world.c; the two ROM tables packed in T_WORLD fmt 3
  (staged at $7F:E000/$7F:E100 in the wram view). VALIDATED: --checkowobj over 1000 frames =
  124,740 fields, 0 mismatches -- including the spawner's RNG-driven re-aims (f794/830/842)
  and deaths. The viewer-side scatter/revive ambience was REMOVED (canon replaced it).
- The registered $1B3B-$1B41 scripts remain era-ARRIVAL flights (player mode-1 phase-0).

## (superseded) Respawn investigation (the 'all birds fly north and vanish' report)
EMPIRICAL VERDICT (--owspawnwatch, 30s idle + 30s walking): the ENGINE NEVER RESPAWNS birds.
The flock is spawned once by the world-load script; each bird drifts on its spawn velocity and
dies off-screen (78A1 -> op 52). The only runtime spawns are the 1-2-frame native smoke-puff
children (handler 1DD4, scripts 0E13/0E1F/0E2B/0E37, every ~10 frames from the smoke parent).
The registered area scripts ($1B3B-$1B41, consumed by the PLAYER's mode-1 phase-0 handler
C2/3772->3776, dispatch word at C2/3465) are ARRIVAL FLIGHTS (fly-to-target sequences for
era-gate landings), NOT bird respawns -- and they sit zeroed during normal play.
VIEWER AMBIENCE (field.c, deliberately not in the validated VM): each world entry re-seeds the
flock from the packed snapshot SCATTERED around the camera with varied 16.16 drifts
(0.25-0.625 px/f, all headings, xorshift seeded per world), and dead birds revive after a
90-330 frame cooldown as edge-entering flybys. CtWorldAmbientFrame itself stays byte-exact
(--checkowobj 40740/40740).

## The FADE objects (ops 0x28 / 0x29) -- PORTED 2026-09-14

Op 0x28 = C2/158B `LDX #20A2 / JSR C2/048A`, op 0x29 = C2/1599 `LDX #2105 / JSR C2/048A`, both `LDA #0002`. They allocate a
NATIVE object (C2/048A: first free block from $0C30, 60 of them; class word, +3/+4 and +2 zeroed, the parent's +05..+3F copied
by MVN). The child reads its RATE through the copied pc: `LDY $0007,X / STY $10 / LDA $0009,X / STA $12 / LDY #0001 /
LDA [$10],Y` -- the parent's +07 is the op's own address, because C2/0F86 stores the pc after every advance.

They are the ONLY thing that moves the overworld's brightness: the NMI (C2/015E, full arm when $4C bit 0) writes
`$2100 = $1C | $1D` at C2/031F and runs the object pass C2/051D at C2/0333 (a CLC handler gets +3 bumped at C2/054E, an SEC one
is freed). $1BF6 is their mutex: bit 1 = fade-out running, bit 0 = fade-in running. The world loader frees it: C2/23A8's
C2/23B4 `STZ $1BEC` / C2/23B7 `STZ $1BF6` (after C2/0471, before C2/26D6) -- a field menu's code leaves it set (7E:70BB, leg
95), and without the store the next world's fade-in dies in state 0 (leg 96, 1F3 black; the port stores it since
2026-11-18, host_world.c worldEnterAt; check field-picture-world-load-frees-the-fade-mutex-vs-cartridge).

* C2/20A2 fade OUT (table C2/20AB: 20AF, 20DF). State 0: bit 1 busy -> SEC; else set it, +2++, rate 0 -> `$1C = 80, $1D = 0`
  SEC (a cut); else +0A = rate, +3 = 0 and on into state 1. State 1: wait while +3 < rate; +3 = 0; DEC $1D; at 0 -> `$1C = 80`,
  clear bit 1, SEC.
* C2/2105 fade IN (table C2/210E: 2116, 2152, 216F, 218D). State 0: $1BF6 != 0 -> die; set bit 0; rate 0 -> `$1C = 0, $1D = 0F`,
  state 3 (a cut); else +0A = rate, state 1 (2 if $1D already != 0), +3 = 0. State 1: bit 1 -> die; wait; `$1C = 0`, INC $1D,
  state 2. State 2: bit 1 -> die; wait; INC $1D; at $0F -> die. State 3 / die = clear bit 0, SEC.

Who spawns them: EVERY world's bootstrap runs one `29 xx` (worlds 0-7 on an ordinary entry: `29 02`; world 0's cutscene arm
`29 06`; the attract's flyover `29 00`), the attract's legs end `28 01 / 38 12 / ... / 05`, the menu's two fades are the VM
scripts $C2:2EC1 `28 01 52` / $C2:2EC4 `29 01 52`, and the interactive location entry (main-loop state 3, C2/2402) spawns
$C2:2EC1 and waits 18 NMIs before writing $0100.

The world loader (C2/012F zero-fills $0000-$00EF, C2/0143 `$1C = 80`) runs with NMITIMEN = 0, so no pass happens in its window
and the world opens force-blanked until its own fade-in object lights it.

MEASURED. Forest hop into world 0 (`--monitor 7E0100:2,7E001C:2,7E1BF6:1 --from saves/forest_exit.state --btnscript
"0:10,20:380"`): $0100 = 1F0 at f28 with `$1C = 80 00` written at C2:0147; $1BF6 = 01 at f91 (C2:2120); $1D 01 at f93 (C2:216D),
then +1 every 2 frames (C2:2185) to 0F at f121, $1BF6 = 00. The attract's world 5 (from saves/attract_cena_inicial.state):
$0100 f67, first NMI f103, `29 00` -> `$1D = 0F` + $1BF6 = 01 at f106, 00 at f107; `28 01` at f319, $1D 0E..01 over f320-f333,
blank f334, op $05 at f337. The port: the same shapes to the frame, 2 frames later relative to $0100 (the loader's price for
world 5 is 39 frames against the cartridge's 36).
Truce market -> world 0 shows the first step THREE frames after $1BF6 = 01, not two: the NMI's `$4C` bit-0 arm skips the pass on
a frame the main loop has not released (the entry's song JSL); not modelled.

Port: world.c `case 0x28/0x29` + obFade; field.c holds the loader's whole window with no pass (`owLoading`), takes INIDISP
before the pass, lights nothing itself on entry, and leaves on op $05 at once (state 2 is `JML $C0:0000`).

THE LOCATION ENTRY (state 3) -- PORTED the same day. C2/35E5 `$027C = 3`; C2/2452 `LDA #C2 / LDX #2EC1 / JSR C2/04D9` (a VM
object on a BANK-$C2 script: C2/0F67 takes the bank from +09, so world.c's object VM now reads its scripts through the bank --
`obScript`, the ROM image lent by the host); C2/2461 `LDX #0012` NMI waits; C2/2470-24D2 = C2/1100's stores over `$7E:7E03,X`
WITHOUT C2/115E's `$027C = 2` (state 3 falls into state 2's code). C2/04D9's MVN copies from the block $4E names, which the pass
keeps (C2/053C `STX $4E`). MEASURED from saves/ow_w0.state walking onto the Truce door (`--btnscript
"40:72,20:8,40:8,0:22,100:2,0:80"`): $027C = 03 f111, $1BF6 = 02 f112, $1D 0E..01 f113-f126, blank f127, $0100..$0109 =
`0011 16 2C 04 01F0 2D 26 01` at f129, $027C still 03. The port's --worldtest: +1, +2..+15, +16, +18 from the press, identical
(check ow-location-entry-fade-vs-oracle). Still the host's: the menu's two fades (field.c menuPhase, modelled on these numbers),
and the record's `$1FF` arm (C2/2417, a free-roam re-arm) is not taken.

## The PALETTE ROWS (op 0x04, classes $1DD4 / $1E38) -- PORTED 2026-09-15

The overworld's colour animation (world 0's sea, world 3's rows 3 and 4, the 1000 A.D. attract white-out) is object code
writing a CGRAM SHADOW; nothing in the host rotates colours.

**Loader.** C2/000F runs `JSR C2/1DB5` before the loader: `STZ $0920,X` over $0920-$0B1F and `STZ $0B20,X` over $0B20-$0B2F
(16-bit). C2/2D2D (inside C2/2CC1) copies `$7F:8C00 -> $0920` ($201 bytes, `MVN $00,$7F`) and `$C6:F620 -> $0B00` ($21 bytes).
C2/2930 decompresses the palette-animation packet (`$C6:FEA0` table, id `[$ED+$0B]`, bit 7 = none) to `$7E:C000`. C2/23C8
`LDA #03 / TSB $4C`. (C2/2902, id `[$ED+7]` from `$C6:FE20` to `$7E:B800`, is the same family and is not ported.)

**NMI.** C2/0172 `LDA $4C / BIT #01` -- the full path only when the last pass completed; C2/01A6 `BIT #02` DMAs `$0920` (512
bytes) to CGRAM; C2/01CC `STZ $4C`; the object pass runs after; C2/033B `LDA #01 / TSB $4C`.

**Op 0x04** (C2/10CD, length 6): `04 lo hi bank row rate` -- the operands go into the SCRIPT'S block (+35/+36, +37, +32, STZ +33,
+34) and C2/048A allocates class $1DD4 with the MVN of +05..+3F.

**Class $1DD4** (two frames): state 0 -- a non-zero +34 allocates class $1E38 and dies (SEC); otherwise INC +2, INC `$0B20+row`,
WMADD = `$0920 + row*32`, 32 bytes from `[+35..+37]` through $2180, `TSB $4C #02`, CLC. State 1 -- DEC `$0B20+row`, SEC.

**Class $1E38** (the row fade, `JMP ($1E41,X)` 1E47/1E86/1EB5): state 0 stores +09 = rate, +0D = bank, +07 = row, +0B = source,
+0E = the shadow address, INC `$0B20+row`, and C2/1EC0/1F11 compute one descriptor per channel per colour into +10..+3F
(0 = equal, the rise when the target is above, `$80 | (fall + $1F)` below). State 1: if `$0B20+row != 1` another object took
the row -> state 2; else every `+03 >= +09` frames C2/1F85/1FCC steps each channel through the table `$C2:2062` (32 zeroes, 32
ones: a rising descriptor tests `T[d]` and counts up, a falling one `T[d & $3F]` and counts down), `TSB $4C #02`, and after 32
steps state 2. State 2: DEC `$0B20+row`, SEC.

**Scripts.** World 0 row 2: `04 00 C0 7E 02 00 / 0D 22 0A / 36 8B 0E` x4 over $C000/$C020/$C040/$C060 (a frame every ten).
World 3: row 3 over four frames and row 4 over three, a frame every eight. The attract's 1000 A.D. end: `04 E0 F5 C6 08 01`
(row 8 fades to `$C6:F5E0`) then rows 0-F set to it at once.

**Measured** (saves/attract_cena_inicial.state, `--monitor 7E0A20:32,7E0960:32,7E0980:32 --diff`): row 8 steps at f8826-f8844,
all rows white f8845. PORT (CT_OWPALTRACE): the same 20 row-8 values, each one uploaded at leg +215..+234 against the
cartridge's writes at +212..+231; world 3's row 3 the same four frames on the same 8-frame period. The port used to rotate
colours $24-$2E every ten frames in every world -- world 0's row 2 by luck, world 3's mountains by mistake (the attract survey's
"patches" on 1F3).

A trap found on the way: without C2/1DB5 the port's `$0B28` held $25 from the field, so the row-8 fade saw another owner and
quit on its first step.

## The picture is the NMI's latch -- the SCROLL too (2026-09-15)

The overworld NMI's full path writes BG1/BG2/BG3 HOFS/VOFS from the `$20..$2B` shadows at C2/01DA-0211, uploads the CGRAM
shadow at C2/01A6, pushes INIDISP at C2/031F, and only then runs the object pass (C2/0333) that moves the camera. So the
frame on screen shows the camera, the OAM, the palette and the brightness of the PREVIOUS pass, all four in step. field.c
already took INIDISP, OAM and (now) CGRAM at that point but drew BG with the camera the pass had just written, one pass ahead
of the rest. `World.camShow` / `posShowX/Y` are latched there and worldCompose draws with them. MEASURED (tools/
attract_bg_cmp.py): world 5's flyover port f2240 vs cartridge f206 56100 / 56320 (with the pass's camera the best frame was
f2239 at 55723, its palette rows a pass behind), world 7 port f4520 vs f3076 56267 / 57344 (was 55382). The "one scanline up"
(dy = -1) residual is not this: with the latch dy 0 still reads 39805.

## The objects' random cursor starts at 0 on every world load (2026-10-19)

C2/23A8, the world loader's init: `JSR C2/26A8 / JSR C2/232D / JSR C2/0BF6 / JSR C2/0471`. C2/232D is `STZ $1B30 / STZ
$1B31` -- the cursor of C2/2336 (`LDX $1B30 / LDA $C0FE00,X / INC $1B30`), the byte the gulls' aim (C2/7575) and launch
(C2/7598) take. The port's world entry did not clear it and carried the field's value in. MEASURED (the playthrough's leg 03,
Crono's house onto 1F0, `--monitor 7E1B30 --writer`): 00 at f1116 (C2:2332), then 02, 04, .. at each gull; the port started
from 40 and every gull flew elsewhere. field.c's world init clears it in the ROM's order.

## The world load's zeroing block, C2/2C1D (2026-10-19)

`STZ $027C / $027D / $47 / $48 / $49 / $0280 / $0281 / $0282 / $1B58 / $1B59 / $1BF7 / $02B1 / $02B2 / $02B3`, then
`LDX #FFFF / STX $1B32 / $1B34 / $1B36`, `$02AE = $7E29AE`, `LDA #04 / TRB $0294` -- the scanner's state, the banner's name
and clear request, the scanner's three finds. The port wrote only $027C and $02B1-3 and carried the field's other bytes in.
MEASURED (the playthrough's leg 14, Truce Canyon onto 1F1, `--monitor 7E1B58,7E1B32,7E0282 --writer`): 00 / FFFF / 00 at
f2372 (C2:2C35 / 2C4A / 2C32); the port kept the field's `$1B58` = 0A and `$0282` = 02, and the banner (C2/5628) wrote
"Leene Square" over the lead. field.c's world init now writes the whole block.

The BG3 drift (C2/75C3 / 75FD / 7702 / 77F2) stores `$24` / `$2A` back into WRAM (C2/7737-774F); the port kept them in its
camera only. world.c's object pass writes them after each visit (no picture change: the renderer reads the camera).

## The natives of 2026-11-18 (the picture-audit triage's ranks 4 and 5)

Op 0x34 targets (bank C2, M = 8, X = 16, `LDX $4E` = the caller's block) and op 0x4E far targets (bank C6) the port
named UNDERIVED and skipped. Each from `tools/romdis.py`; measured on the rule's cartridge in playthrough legs 44, 86, 115.

- **C2/7A0C, C2/7A31** -- a random place: `JSR C2/2336 / AND #00FF / CLC / ADC #0220 (7A31: #00E0) / STA $0014,X`, then
  `JSR C2/2336 / AND #00FF / CLC / ADC #0038 (7A31: #FFB8) / STA $0018,X`. Lavos's rain on 1F7 (leg 44 f3900).
- **C2/7A56** -- the record's static: `$7E:8A35` = `F0 .. .. F0 .. .. 00`; `$4310` = 0D42 and `$4320` = 0F42 (DMAP 42,
  indirect, write twice: BG1HOFS and BG2HOFS), both tables $7E:8A35; `TSB $4A` #06; `MVN $7E,$C0` of 0x1C0 bytes from
  C0:0000 to $7E:8B56 (buffer A: the reset code's bytes read as scroll words); `LDA $20 / STA $7E8DF6` and an `MVN` that
  repeats that word down 0x1C0 bytes (buffer B: the plain scroll). The entries' pointers are the NMI's copies of `$8A21`
  / `$8A23` (C2/02B2).
- **C2/7AAF** -- `$8A21` and `$8A23` each + 0x40, back to 8B56 at 8D16. **C2/7ADA** -- 8B56 / 8C36 (buffer A).
  **C2/7AEB** -- 8DF6 / 8ED6 (buffer B).
- **C2/7911** -- a window circle a frame: buffer 8B56 (+24 bit 0 clear) or 8DF6; `$8A21` = `$0356` = it, `$8A23` = it +
  E0; `INC $0024,X`; `$0350` / `$0352` / `$0354` = the LOW bytes of +14 / +18 / +22 (8-bit stores); `$0358` = 7E; `TDC /
  JSL C3/0008`. The Magic Cave's beam on 1F1 (leg 86 f14947-f15146).
- **C6/E000** -- byte for byte C6/E448 (window 1's table on channel 1, `TSB $4A` #02).
- **C6/E170** -- the fixed colour's ramp: `$7E:8A42` = `F0 .. .. F0 .. .. 00`; `$4320` = 3240 (DMAP 40 to $2132), table
  $7E:8A42, `TSB $4A` #04; `$8A25` = 9176, `$8A27` = 91E6; $9176-$91E6 = FF, $91E6-$9256 = E0; then through WMDATA at
  $91E6: F0 down to E9 twice each, E8 down to E1 four times each (48 bytes). **C6/E1FF** -- the same 48 bytes at $9176 +
  the caller's +22. **C6/E237** -- `$00 = ($1BA9 & 3C) >> 2`. The Blackbird's flight over 1F4 (leg 115 f9980-f10230).

The compositor's side (src/app/field.c): a channel aimed at $210D gives BG1's H scroll by the line (as $210F / $2110 / $210E
already did); one aimed at $2132 the fixed colour by the line (owFixLine: the byte's bits 5 / 6 / 7 name the components).
The far-target fallback names each unknown target once (it named the first only, which hid C6/E170 behind C6/E000).

### The loader's maps are the ROM's packets (C2/295E / 298C / 29BA / 29E8)

`LDY #0010 / LDA [$ED],Y / BMI` (none) `/ ASL A / ADC [$ED],Y / TAX / LDA $C6FF00,X ..` then `JSL C3/0002`: C6:FF00[header
+10] to $7E:3000, C6:FF20[+11] to $4000, C6:FF80[+12] to $7000, C6:FFA0[+13] to $7200. The container's world asset holds
a capture of those buffers; it equals the packets on worlds 0, 2, 3, 5, 6, 7, differs by one BG1 cell on world 1 (grid
offset 0F81) and by 34 on world 4: the Blackbird (blocks 71-C4 at BG1 cells (41..48, 19..24)), which is in the packet and
which the capture's story had removed by script. world.c CtWorldLoadMaps decompresses the packets at every load; the
capture stays the fallback of a run with no ROM table.

### C2/09C5's extent

18 block columns (`LDA #0012 / STA $02`) by 16 block rows (C2/0A6C `LDA #0010`), starting at the block that holds the
cell left of / above the cursor: `$0C` = (`$E3` * 8 - 8 if bit 3 is set, else - 16) & 01FF, `$0E` the same on `$E7` & FF.
Each block column is staged through `STA ($E0),Y` (left tile column at Y = 2 * row, right at + $40) and sent by C2/0ADC's
two $40-byte DMAs with VMAIN 81; `$E0` does not move, so the ring keeps the 18th column's words. The world loader's first
step is C2/26A8 (all of VRAM cleared by a fixed DMA), so after a load the other 28 columns are 0000. MEASURED: leg 44
f2400 (1F7, `$E3` 44, `$E7` 27): columns 2..37 written, row 5 = the world's row 45; the port (64 columns round the camera,
rows from `$E7` - 2 whatever its parity) differed in 490 words, 0 now. The hidden columns show only when a line's scroll
leaves the camera's (the static above). OPEN: during a scroll the hidden columns still differ in places (leg 44 f1000-
f1600, 30-100 words: the ring's leftovers a row's whole-slot DMA carries) -- not on screen in any measured picture; and
C2/2C93's rebuild after the time gauge / world map has no VRAM clear before it (the gauge's own tiles stand in the columns
it does not write) -- not ported, not measured.

### The world's entry and the object page (C2/0471, C2/04D9; 2026-11-19)

C2/0471 zeroes the CLASS WORD of each of the 64 blocks ($0B30 + $40 k) and sets `$4E` = 0B30; nothing else of the
page is touched. C2/048A (every allocation) writes the class, `STZ $0003,X` (16-bit), `STZ $0002,X` and MVNs the
parent's +05..+3F. The bootstrap object (C2/2C8B -> C2/04D9 -> C2/048A, parent = block $0B30) therefore inherits the
field's bytes $0B35-$0B6F, then takes its pc ($7F:0400), bank and `STZ $000A,X`; every other object descends from it.
Unallocated blocks keep the field's bytes, and the field's tables that share the page ($1600 facing, ...) come back
as the world left them. The port zeroed the whole area (leg 84: `$1608` / `$160A` 01 -> 00 across the 1F0 visit).
Check leg-cells-world-entry-zeroes-class-words-only-vs-cartridge. Found with it: op 00 (C2/1039-108A) zeroes +0E / +0F too (`STZ $000E,X`, 16-bit) -- the port left the attribute +0F, which the bootstrap now inherits from the field (40 on leg 44: every child of 1F7 drawn flipped).

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/app/field.c`; the code keeps the ROM reference and points here.

* **CT_OWBOOTSTRAP's comparison with the capture** (`src/app/field.c`, above `#define OWBOOT_CYCLE(c) ((c) == 0x1DD4 || (c) == 0x1E38)`).
  Compared with the oracle: objSnap is the capture the world asset was packed from (`ct.exe --owforce` +
  `--peek`), so its class per slot is what the cartridge built for the same entry. The bootstrap slot $0C30 is
  skipped: in the capture it already holds what the bootstrap object turned into.
  The palette-row classes $1DD4 (alive two frames in eight or ten, op 0x04 in a looping script) and $1E38
  (thirty-two steps) depend on where in their cycle the capture was taken, so they print as `cycle` and stay
  out of the counts and the set; CT_OWPALTRACE checks them against the oracle.

Detail that stood as comments in `src/core/world/world.c`; the code keeps the ROM reference and points here.

* **The anim sub-VM's opcodes as the source listed them** (C2/0E1D, table C2/0E4A; the pointer is written back to +0B).
  0 (0E5A) len 2: object byte at [operand] := 0; 1 (0E6B) += 1; 2 (0E7E) -= 1. 3 (0E91) len = the operand
  sign-extended: a relative jump (negative loops the sequence). 4 (0EA3) len 4: show a frame (the descriptor at +1); +0F
  bit 6 = hold (park); else a zero dwell +0E is loaded from +3 and the op parks; later visits DEC it and park; the DEC
  that reaches 0 advances. 5 (0EDC) len 2: wait, the same dwell protocol without a frame. 6 (0F00) len 8: queue a VRAM
  upload for the NMI. 7 (0F35): unreached by the C3:E000 sequences; parks.
* **The anim descriptor's word2** (above `CtWorldAnimDesc`). [u8 pieceCount] then pieceCount x { s8 dX, s8 dY, u16 word2
  }; word2 bits 0-8 are the tile name (added to the tile base +10 by C2/0DBE), bits 9-13 palette/priority (zero in ROM
  data, OR'd from the attr +0F), bit 14 H-flip, bit 15 V-flip.
* **Op 0x30's table** (above `CtWorldAnimPtrForId`). `C2/1CDC  AND #$00FF / ASL A / TAX / LDA $C3E000,X / STA $000B,X /
  LDA #C3 / STA $000D,X` -- ids $00..$A5; the mask is eight bits (`AND #$00FF` truncates the 16-bit operand read).
  ctOwAnimC3 is ROM $C3:E000..FFFF, so its first 0x14C bytes are the pointer table.
* **Op 34's natives** (above `obRnd`). 78A1 = on-screen visibility -> $00 (margin +16 px, view 288x272). 754D/7598 = the
  bird spawner's aiming pair: a random X inside the view at camY+256 (just below the screen) and a launch velocity from
  the 16-entry 16.16 ROM table. The loaders stage the tables at $7F:E000 (RNG) / $7F:E100 (velocities).
* **C2/7A56's listing.** `7A56 LDA #F0 / STA $7E8A35 / STA $7E8A38 / TDC / STA $7E8A3B`; `7A65 LDY #0D42 / STY $4310 /
  LDY #0F42 / STY $4320 / LDY #8A35 / STY $4312 / STY $4322 / bank 7E x 4`; `7A88 LDA #06 / TSB $4A`; `7A8C REP #20 / PHB
  / LDX #0000 / LDY #8B56 / LDA #01BF / MVN $7E,$C0` (buffer A = ROM C0:0000-01BF); `7A9B LDA $20 / STA $7E8DF6 / LDX
  #8DF6 / LDY #8DF8 / LDA #01BE / MVN $7E,$7E / PLB / RTS` (buffer B = the word $20 down 0x1C0 bytes).
* **C2/7911's listing** (the source names 1F3's Magic Cave, the pulsing disc). `7911 LDX $4E / LDA $0024,X / LSR A / REP
  #20 / BCC ->7923`; `791B LDA #8DF6 / LDY #8ED6 / BRA`; `7923 LDA #8B56 / LDY #8C36`; `7929 STA $7E8A21 / STA $0356 /
  TYA / STA $7E8A23 / SEP #20 / INC $0024,X`; `793A LDA $0014,X / STA $0350 / LDA $0018,X / STA $0352 / LDA $0022,X /
  STA $0354` (8-bit stores); `794C LDA #7E / STA $0358 / TDC / JSL C3/0008 / RTS`.
* **C2/7981** -- its circle a frame into channel 2's double buffer: `7981 LDX $4E / INC $0024,X / LDA $0024,X / LSR A /
  BCS ->7991 / LDY #9176 / BRA`; `7991 LDY #9416`; `7994 STY $0356 / LDA #7E / STA $0358 / LDA $0014,X / STA $0350 / LDA
  $0018,X / STA $0352 / LDA $0022,X / STA $0354` (8-bit stores) `/ LDA #01 / JSL C3/0008`; `79B4 REP #20 / LDA $0356 /
  STA $7E8A25 / CLC / ADC #00E0 / STA $7E8A27 / RTS`.
* **$C6:E241 / E27E as op 0x4E runs them.** E241: HDMA channel 2 over $2127 (DMAP $40, table $7E:8A42, bank $7E),
  `TSB $4A` #04, the object's +$22 -> $0350 and +$24 -> $0352 (bank $7E), JSL C3/000E; both: $7E:8A25 / $8A27 = the table
  half C3/01E4 wrote (+0 or +$E0 by $0351) and +$70. The routine's seed reads the rule's virtual beam
  (field_window_wipe.md, "The virtual beam"). E448 / E470, the window installs: the indirect table $7E:8A35 (E470:
  $8A42) = `F0 .. .. F0 .. .. 00`, HDMA channel 1 (2) = DMAP 41 over $2126 WH0/WH1 ($2128 WH2/WH3), `TSB $4A` #02 (#04).
  The entries' pointers are the NMI's copies of $8A21 / $8A23 ($8A25 / $8A27, C2/02B2-02DE). C6/E000-E027 are the same
  bytes as E448 (1F3's Magic Cave).
* **$C6:E072 / E568** -- the dark sky's ramp over world 1F3 after the Black Tyrano (playthrough leg 104, the cartridge's
  f91441 on: C6/E0DE's writes): E072 installs HDMA channel 1 as DMAP 40 over $2132 COLDATA, the indirect table $7E:8A35 =
  `F0 .. .. F0 .. .. 00` (E074-E082, the bank 7E E08F-E094), `TSB $4A` #02, `$8A21 = 8B56`, `$8A23 = 8BC6` (E09D-E0A7);
  then fills $8B56-$8C35 with FF (E0AC-E0BC: a word FF 00 and an overlapping MVN of DF bytes), thirty runs of eight lines
  FE, FD .. E1 from $8C36 (E0BF-E0EA) and $8D26-$8E05 with E0 (E0EC-E0FC). E568 (a call a frame) moves both entries'
  pointers down eight lines: `$8A21 += 8`, `$8A23 += 8` (E568-E582). The NMI copies them into the table (C2/02BA /
  C2/02C2), so the fixed colour that the main screen's BG1-4 subtract falls from 15 at the top to 0.
* **$C6:E101** -- a random place on a table (the cartridge's chain from the Tyranno lair onto world 1F3): SEP #10, two
  bytes of C0/FE00 at the 8-bit cursor $1B30 (E103-E112: `$00` = the second, A = the first; the cursor two on); A * the
  object's +22 (8-bit, `$4202` / `$4203`), the product's high byte rounded up when its low byte has bit 7 (E125-E132) and
  lowered by one when it reaches +22 (E133-E138); +18 = it + 88 (16-bit); the byte at [$10] + (+18 - 8) * 2 -- the high
  one when `$00` has bit 7, else the low one -- is +14 (E145-E16F).
* **$C6:E170's listing.** `E170 LDA #F0 / STA $7E8A42 / STA $7E8A45 / TDC / STA $7E8A48` (the table `F0 .. .. F0 .. ..
  00`); `E17F LDY #3240 / STY $4320 / LDY #8A42 / STY $4322 / bank 7E / LDA #04 / TSB $4A` (channel 2 = DMAP 40 to
  $2132); E197 $7E8A25 = 9176, $7E8A27 = 91E6; E1A8 $9176 = 00FF, MVN 9176 -> 9177 x $70 (FF down $9176-$91E6); $91E6 =
  00E0, MVN 91E6 -> 91E7 x $70 (E0 down $91E6-$9256); E1CF WMADD = 7E:91E6; eight values F0 down to E9 twice each, then
  eight (E8 down to E1) four times each (E1DC-E1FC).
* **The bank-C6 picture loaders' shape.** `LDX #dst / STX $0303 / LDA #7F / STA $0305 / LDX #x / REP #20 / LDA tbl,X /
  STA $0300 / SEP #20 / LDA tbl+2,X / STA $0302 / JSL C3/0002 / RTL` -- C3/0002 = C3/0557, the LZ routine; its
  $0308-$0316 workspace is not kept, as everywhere else in the port. Lavos's rising (overworld 1F4) runs E028 (the
  picture, then op 0x03 sends it to VRAM) and E04D (its palettes: the three op-0x04 rows after it read
  $7F:8C00/8C20/8C40).
* **A full object table restarts its last block** (ops 09 / 43, C2/048A / C2/04CD; 04C8 TYX after the MVN). MEASURED on
  the rule's cartridge, playthrough leg 44 (the Day of Lavos record, 1F7): the bracket's four corners spawn a trail clone
  a frame each (7F:0751 `09 D4 07 7F`), the table is full on f1514-f1516 and the failed spawns rewrite block 63's pc
  (`$1AF7`, C2/04F0) -- the bottom-left clone there restarts its blink (`0D 22 08`) and lives to f1531; the port's ran on
  and was gone two frames early, its blink in the opposite phase (23 px).
* **Op 3E, C2/1947** (the attract's flyover driver: `13 E3 00 60 / ... / 3E 01 / 3E 02`). 09D8-09E7: $20,X = $E3,X << 3,
  $26,X = $E7,X << 3. In the port: the camera set, the layer rebuilt (owTilemapBuildBg) and a column already queued for
  it dropped.
* **C2/09C5's extent, the addresses.** `$0C` = (`$E3` * 8 - 8 or - 16) & 01FF by the cell's parity (C2/0A15-0A29), `$0E`
  the same on `$E7` (C2/0A2B-0A3F). 36 of the 64 columns: the others keep what VRAM held (zeros after the loader's
  C2/26A8).
* **Op 0x32's pixels** (C2/164B). `167F JSR C2/1784 / BCC / $00 = 1: JSR C2/0568 / $00 = 2: JSR C2/0568` (BG1 and BG2 by
  $01); 1694 unless $1BA7 bit4 / $1BAA bit5 / $1BAF bit1: `$24 += $01` (sign-extended; BG3); `16BC JSR C2/17AB / BCC /
  $00 = 1,2: JSR C2/066C` / same gates: `$2A += $01` (the Y twin).
* **Op 51, C2/16FA.** 16FA-1708: +0A, the four accumulators zeroed, on into the step the same visit; 171B DEC +0A / BNE,
  and 0 -> LDA #0003; 172E JSR C2/1784 / BCC / `$00 = operand 1 / JSR C2/0568`, 1743 JSR C2/17AB / BCC / `$00 = operand 1
  / JSR C2/066C`. C2/0568 / 066C take the layer as `$00 & 3` (1 = BG1, 2 = BG2, 0 = nothing). Lavos's rising pans BG2
  with it (`51 02 01` at pc 0721 / 0774).
* **The byte-copy family C2/1302-1369** (16-bit A, `LDA [$58],Y` reads the op's own bytes, ($4E) = this block):

      16 off lo hi        C2/1302  `LDA ($4E),Y / STA $0000,X`    $7E:hilo := block[off]      4 bytes
      17 off lo hi        C2/131C  `LDA $0000,X / STA ($4E),Y`    block[off] := $7E:hilo      4 bytes
      18 dst src          C2/1336  `LDA ($4E),Y / STA ($4E),Y`    block[dst] := block[src]    3 bytes
      19 dlo dhi slo shi  C2/1350  `LDA $0000,X / STA $0000,Y`    $7E:dst := $7E:src          5 bytes

  The attract's 2300 A.D. walkers (world 2, blocks 11-13) read the party through op 17.
* **Their block-byte branches C2/1398-141D** (the $22/$23/$25 family's twins on the object's own block):

      1C off d      C2/1398  `LDA ($4E),Y / BNE ->len`      branch if block[off] == 0      3 bytes
      1D off d      C2/13B8  `LDA ($4E),Y / BEQ ->len`      branch if block[off] != 0      3 bytes
      1E off v d    C2/13D8  `CMP ($4E),Y / BEQ ->len`      branch if block[off] != v      4 bytes
      1F off v d    C2/13FC  `CMP ($4E),Y / BNE ->len`      branch if block[off] == v      4 bytes

* **The fade objects' counter** (above `obFade`). $1BF6: bit 1 = fade-out running, bit 0 = fade-in. The rate is read
  through the copied pc. A step waits until the block's +3 (bumped by C2/054E after every CLC) reaches the rate, then
  clears it. M is 8-bit in both handlers (C2/053A `SEP #20`), so +3 is one byte.
* **The row fade's descriptors** (class $1E38). C2/1EC0/1F11 store one descriptor per channel and colour into
  +10/+20/+30 + k: 0 equal, the rise, or $80 | (fall + $1F); 1E86 leaves if another object took the row. C2/1FCC moves a
  channel when `$C2:2062,d` is set (32 zeroes then 32 ones, so a rise of n moves in the last n steps, a fall in the
  first n). The step interval +09 is the op's +34.
* **The NMI before the object pass** (C2/02C2-02D1, in `CtWorldAmbientFrame`). The indirect HDMA entries ($7E:8A36..,
  8A43.., 8A50..) are refreshed from their pointers ($8A21-$8A2C), where e.g. $C6:E28F/E2A2 leave the half C3/01E4 wrote
  last frame, so a frame's window comes from the previous call's table (host_world.c owWin1Line reads the entries). The
  NMI also pushes HDMAEN ($4A) and WH0/WH1 ($3B/$3C, C2/025F-0266) before the pass, so a change the pass makes (E241's
  `TSB $4A` #04) reaches the registers at the next NMI.
* **The streaming's RAM** (above `owW16r`). The steppers, writers and queues work through the direct page, stage words
  through `STA ($06),Y` with $06 = $E0 (bank $7E) and append DMA records to the NMI queue at $60 + $5F (shared with anim
  op 6, C2/0F00). The port delivers the maps through st->pend and also keeps those RAM bytes: C3/02DD (the seed) folds
  $0008 into $0386 when the world's window object calls it later in the same pass (sequence_table.md 11.13).
* **The map packets** (above `CtWorldLoadMaps`). The block definitions C6:FF00[header +10] to $3000, the two block grids
  C6:FF20[+11] to $4000 ($4000 BG1, $5800 BG2), C6:FF80[+12] to $7000 and C6:FFA0[+13] to $7200 (`LDA [$ED],Y / BMI`).
  1F4's Blackbird stands in BG1's packet, blocks 71-C4 at cells (41..48, 19..24), until its script takes it out --
  playthrough leg 115 f10200; the asset's capture had been taken with it gone.
* **C2/1100, op $05.** It drives the attract demo off the overworld: its flyover has no player or input
  (sequence_table.md 9.1), so only this op changes $0100. `ct.exe --callrom C21100 --writes` lists the writes. The
  column's high byte ($0107/$04FE, 16-bit) is overwritten by the row ($0108/$04FF, 8-bit). State 3 (C2/2470-24D2) falls
  into state 2's code, so $027C stays 3.
* **Op 0x4E, C2/181C.** The three operand bytes are a 24-bit address loaded into $5B/$5D; the target returns with RTL
  and the handler returns a literal 4, so the script's control flow does not depend on the target. A host without the
  window hook (ct_world or the oracle) reports the call and advances.
* **The script's bank.** The menu's two fades and the location entry's fade-out are scripts in bank $C2 ($C2:2EC1 `28
  01 52`, $C2:2EC4 `29 01 52`, spawned by C2/04D9 with A = $C2).
