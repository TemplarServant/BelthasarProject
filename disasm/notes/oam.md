# OAM / sprite rendering — byte-exact port (in progress)

Goal: port CT's sprite/OAM build to C, validated frame-by-frame against the oracle (the
project's core method). The native field engine composites sprites *approximately*; this
milestone reproduces the *exact* OAM the game builds, so the half-priority split and every
sprite attribute match the real machine.

## Tooling built for this (all in `ct.exe`)
- `--dumpoam <out> [--frames N] [--mash]` — run the oracle N frames (optionally mashing into a
  new game), then dump the **canonical OAM** (128 sprites x {X,Y,tile,attr} = 512 bytes, then
  the 32-byte high table) to `<out>`, plus the full WRAM to `<out>.wram`. The ground truth.
- `--findoam [--frames N] [--mash]` — mash N frames, then log 60 frames of CPU writes and
  report which PCs write the shadow OAM buffer, and the DMA channels' state. Finds the routine.
- The CPU **write log now captures the writer's PC** (`CtWrite.bank/pc`, set in the write hook
  from `mem`=the `Snes*`) — reusable for locating *any* routine that writes a target region.

## Fixed: the mash input was pressing the wrong buttons
LakeSnes `input_read` shifts out **bit 0 first** (B), and the auto-joypad read maps
`currentState` bit *i* -> register bit `15-i` (snes.c:244-251). So the serial-order bits are
**Start=0x08, A=0x100, Down=0x20** — but the old mash used the `$4218` register-order bits
(0x1000 / 0x80 / 0x400), i.e. it pressed Right + L + nothing and never started the game. Fixed
in `runPlayFlags` / `runSaveState` / `runDumpOam` / `runFindOam`. (This also explains why the
old "mash to flags / savestate" only ever captured the boot state.) With the fix, mashing now
reaches a new game (the 1999 AD intro flyby is visible by frame ~3000, with real character
sprites in the OAM — e.g. spr 28-35, and spr 30-31 at OAM priority 3 = the bottom-half-in-front
case our position-based priority reproduces).

## Found + confirmed: the shadow OAM is at `$7E0700`
Confirmed THREE ways:
1. Matching the live PPU OAM against the WRAM dump is an **exact 512/512 + 32/32** hit at
   `$7E0700` (512-byte main, 128 x {X,Y,tile,attr}) + `$7E0900` (32-byte high table).
2. The **OAM DMA source is `$00:0700`** (channel 7, B-bus `$2104`/OAMDATA), set up in the NMI
   at **C0/ECCB** — and `$00:0700` is the low-WRAM mirror of `$7E0700` (banks `$00-$3F`/`$80-$BF`
   `$0000-$1FFF` mirror `$7E0000`). So the game DMAs the 544-byte OAM from `$7E0700` each frame.

## Reaching gameplay: the timed input script (`--script`)
Mashing only ever lands in static cutscenes (the OAM is not rebuilt there). A **user-provided
timed input script** drives the oracle from boot to **1000 AD gameplay** (Crono's house, Mom:
"I want you to behave yourself today!") where the player is controllable and the OAM is rebuilt
every frame. Encoded in `ctDriveScript` (`CT_PLAY_SCRIPT`, ~60 fps, serial-order bits): wait 4s,
B, wait 3s, A, wait 2s, Start, wait 1s, Start, wait 40s, then A x8 with the given waits.
`--dumpoam`/`--findoam`/`--fb` take `--script` to use it.

## Found: the OAM-build routine at C0/B330-B3FF
With `--script`, `--findoam` catches **960 writes to the OAM buffer from 3 PCs** (C0/B34B,
C0/B3A1, C0/B3C5 — i.e. the `STA $0000,X` at B348/B39E/B3C2). The routine copies **assembled
sprite OAM bytes** from `$7F4F00,X` into the OAM buffer (`$00:0700` via the write pointer), one
priority group per pointer:
```
B341: LDA $7F4F00,X ; B345: LDX $0181 ; B348: STA $0000,X ; INX ; STX $0181   ; group A
B397: LDA $7F4F00,X ; B39B: LDX $0185 ; B39E: STA $0000,X ; INX ; STX $0185   ; group B
B3BB: LDA $7F4F00,X ; B3BF: LDX $0189 ; B3C2: STA $0000,X ; INX ; STX $0189   ; group C
```
plus a loop (B36E) that writes 4 high-OAM bytes from `$7F4BC0,X` via `$2180`/WMDATA (DP=$2100,
`STA $80`). Driven by the per-object sprite state at `$0F80,X` (visibility/priority bits, the
`AND #$0C` test) + `$1700,X` (sprite OAM-data pointers) + `$016D` (object index). So the field
sprite -> OAM pipeline is:
1. **assemble** `$7F4F00` (main OAM bytes) + `$7F4BC0` (high OAM) from the sprite objects — an
   earlier stage, not yet disassembled;
2. **copy** `$7F4F00`/`$7F4BC0` -> the OAM buffer `$7E0700` with priority grouping (C0/B330);
3. **DMA** `$7E0700` -> PPU OAMDATA in NMI (C0/ECCB, ch7).

## Stage 1 disassembled: the field sprite engine (C0/B701, per-sprite C0/B788)
Disassembled accurately via the oracle trace at gameplay (`ct.exe --trace N --script` ->
`disasm65816.py`, which carries the real M/X flags). The per-frame OAM build entry is **C0/B309**,
which runs both stages:
- **`JSR $B701` = stage 1 (assemble).** `C0/B701` loops the sprite objects by index `$6D`: it
  reads the object type/visibility (`$1201,X & 3`, `$1B00,X`) and, for each live sprite, calls
  **`C0/B788`**. B788 sets DB=`$7F` and reads that sprite's state — **X = `$0A00,X`** (-> `$C3`),
  **Y = `$0A80,X & $1FF`** (9-bit, -> `$C5`), **OBJ-tile base = `$1700,X`** (-> `$D9`) — then loops
  the sprite's OBJ tiles (step 8, `B7AA`): each tile's X = a per-tile offset `$4BC2,X` + the sprite
  X (`$C3`) -> stored to the assembled-OAM scratch `$7F4BC0,X`, accumulating the X-high bit into a
  per-sprite high byte stored at `$7F4F00 + $6D` (`B7D4`); then the Y bytes = `$4BC4/$4BCC/$4BD4/
  $4BDC,X` + the sprite Y (`$C5`) -> `$7F4BC1/$7F4BC9/$7F4BD1/$7F4BD9,X` (`B882-B8C3`). So stage 1
  turns the per-object sprite state into the assembled-OAM working buffers (`$7F4Bxx` per-tile
  X/Y, `$7F4F00` high bits).
- **stage 2 (copy, C0/B30F-BA61)** then sets DP=`$2100` and, grouped by the object priority
  (`$0F80,X & $0C`; `BIT #$04` selects group A/B/C -> the write pointers `$0181/$0185/$0189`),
  copies `$7F4F00` -> the OAM buffer `$00:0700` (main) and the high bytes via `$2180`/WMDATA.
- the NMI (C0/ECCB, ch7) DMAs `$7E0700` -> PPU OAMDATA.
The full trace-driven listing is regenerable to `disasm/notes/oam_stage1.asm` (gitignored).

## Inputs pinned — the sprite-engine I/O map (authoritative; supersedes the main/high guess above)
Confirmed by cross-referencing the live OAM with WRAM at gameplay (`--dumpoam --script`) and by
`--findoam --watch`. **Note: `$7F4BC0` is the assembled MAIN OAM and `$7F4F00` is the HIGH OAM**
(the earlier sections had these swapped — the static disassembler had mis-tracked the flags).

Per-object sprite tables, parallel arrays indexed by `$6D` = object*2 (16-bit X/Y; live objects
in Crono's house were idx 0x10=Crono, 0x12, 0x16):
- `$7E0A00 + idx` = sprite **screen X** (16-bit) — verified == the OAM X (idx 0x10 -> 137 = spr 28).
- `$7E0A80 + idx` = sprite **screen Y** (9-bit, `& $1FF`).
- `$7E1700 + idx` = the **OBJ-assembly base** (offset into `$7F4Bxx`; 0x320 for Crono). Quasi-static
  (0 writes/frame — set when the animation frame changes), so a read input for the port.
- `$7E1201 + idx` = type / visibility (`& $03`); `$7E1B00 + idx` = a flag; `$7E0F80 + idx` =
  **priority** (`& $0C` -> 3 groups; ties to the position-based OAM priority RE'd at C0/9B4D).

OBJ-assembly scratch at `$7F4BC0 + base`, **8 bytes per OBJ tile** (verified vs Crono's OAM):
`[0]=final X`, `[1]=final Y` (written by stage 1 = sprite X/Y + the offset), `[2]=X offset`,
`[4]=Y offset`, `[6]=tile`, `[7]=attr` (offset/tile/attr = the template loaded upstream by the
animation system from the sprite's frame). The HIGH-OAM byte is assembled to `$7F4F00 + $6D`.

Pipeline (all confirmed): **stage 1** (C0/B701 -> B788) reads the object tables + the `$7F4Bxx`
template and writes `[0]/[1]` (final X/Y) + `$7F4F00` (high); **stage 2** (C0/B309 -> B330) copies
`$7F4BC0` `[0][1][6][7]` -> `$7E0700` (main) via `$2180`/WMDATA and `$7F4F00` -> `$7E0900` (high)
via the 3 priority-group pointers; **NMI** (C0/ECCB ch7) DMAs `$7E0700` (544 B) -> PPU OAMDATA.

## Stage 1 ported + validated BYTE-EXACT (`--checkstage1`)
The per-sprite assembly (C0/B788) is ported to C and proven against the oracle: for each real
OBJ slot (base = `$1700[idx]`, 0x20-aligned), for each of its 4 tiles t (entry at `$7F4BC0 +
base + t*8`): **finalX = (objX(`$0A00[idx]`) + Xoff(`[+2]`, 16-bit signed)) & 0xFF**, **finalY =
(objY(`$0A80[idx]`&$1FF) + Yoff(`[+4]`, 8-bit signed)) & 0xFF**, and the per-object high byte =
**`0xAA | E5`** where E5 accumulates each tile's X-bit-8 two-bits-at-a-time over the B7AA loop
(tile 3 first). Validated by recomputing from the WRAM inputs and comparing to the oracle's
assembled `$7F4BC0[0]/[1]` + `$7F4F00` over 180 gameplay frames: **540 objects / 2160 tiles, 0
mismatches** (X, Y, and high). `ct.exe --checkstage1` (drives `--script`, walks, checks). (Real
objects are at low idx with 0x20-aligned bases like Crono idx 0x10 base 0x320; junk `$1700`
slots have tiny/odd bases and are filtered.)

## Stage 2 ported + validated BYTE-EXACT — the full field OAM build (`--checkoam`)
The OAM-build entry (C0/B276) inits the per-group OAM write pointers to **constants** (DP=$0100):
main `$01DB=$0770` (default -> OAM spr 28), `$01DD=$08A0` (group B -> spr 104), `$01DF=$0710`
(group C -> spr 4); high `$0181=$0907`, `$0185=$091A`, group C high `$0901`. The objects are
iterated as **linked chains**: the **Y-sorted sprite list `$7E0E00`** (byte entries, `LDY #$7E`
down by 2, `BMI` skips empty) gives each chain's HEAD, and `$7E0E81[obj]` is the NEXT object in
the chain (negative = end) — C0/B2A8 + C0/B2B4. Per object, C0/B309 runs stage 1 (`JSR $B701`,
assemble) + stage 2 copy (B30F-BA61): pick the group by priority (`$0F80[idx] & $0C`: 0=default,
&4=B, else=C) and copy the object's 4 tiles `[0][1][6][7]` (X,Y,tile,attr) -> the group's main
pointer (+0x10) and its high byte (`$7F4F00[idx]`) -> the group's high pointer (+1). (OBJ slot
bases `$1700[idx]` are 0x20-aligned; **base 0 is valid** — the first slot, e.g. the group-B obj.)
`ct.exe --checkoam` ports the whole pipeline (stage 1 recompute + stage 2 grouped copy via the
`$0E00`/`$0E81` chains) and compares the built OAM to the oracle's `$7E0700`/`$7E0900`: **12240
bytes over 180 gameplay frames, 0 mismatches, 100% coverage (2880 built == 2880 oracle visible
sprites; all 3 priority groups)**. The field sprite -> OAM build (stages 1+2) is reproduced
byte-for-byte against the real machine.

## Production function `CtBuildFieldOAM` (`src/render/oam.c`)
The validated build is now a reusable C function `CtBuildFieldOAM(ram, oamMain, oamHigh,
wroteMain, wroteHigh)` (`src/render/oam.h/.c`) — it reads the sprite-object WRAM and writes the visible
field sprites' OAM slots, marking which it wrote. `--checkoam` calls it and compares to the
oracle: still **0 mismatches, 100% coverage** (11520 main bytes == the oracle's visible sprites).
The `--vm` 512/512 regression is unaffected.

The full 512-byte `$7E0700` is NOT a clean target for the per-frame build: only ~91 unused slots
are the true clear `{0,0xE0,0,0xE0}`; the rest of the hidden slots are **stale** (Y forced to
0xE0 but X/tile/attr left over from when the object was last visible). So the unused-slot bytes
are persistent OAM state across frames, not output of this build — `CtBuildFieldOAM` correctly
writes only the live objects' slots (which it reproduces byte-for-byte).

## Upstream RE: the Y-bucket sprite-order list (`$0E00`/`$0E81`)
The OAM build's iteration order comes from a **doubly-linked Y-bucket list** built by C0/A988..AA06:
- `$0E00[Y>>1 & $FE]` = the head object of the bucket for sprite Y (`$0A80` low byte). 0x80 = empty.
- `$0E81[obj]` = next object in the bucket chain (0x80 = end); `$0E80[obj]` = prev (0x80 = head);
  `$0E01[obj]` = in-list flag (0 = in list, 0x80 = not). Active gate: `$1B80[obj] != 0`.
- **INSERT (C0/A9CD)**: bucket = `$0A80>>1 & $FE`; insert obj at the bucket HEAD (old head's prev
  -> obj, obj's next -> old head, head -> obj, obj.flag = 0). Empty bucket: head -> obj, prev/next
  = 0x80. Skips if already in list (`$0E01 >= 0`).
- **REMOVE (C0/A98A)**: unlink obj from its bucket (head case: head -> obj.next; middle case:
  prev.next -> obj.next), mark removed.
- Caller (C0/AA07): per object, gated by `$1B80`/`$1A01`; removes from the old bucket + re-inserts
  into the new as the sprite's Y changes -> the list is **incrementally maintained**, not rebuilt.

**The list is STATEFUL** (experiment `ct.exe --checksort`): rebuilding it from scratch each frame
(insert all active sprites at the bucket head in index order) gives 1440 head + 3780 next
mismatches over 180 frames (every frame differs) — the intra-bucket chain order is history-
dependent (which sprite was re-bucketed most recently lands at the head). So a byte-exact port
must **maintain the list state across frames** and apply the same remove/insert ops in lockstep,
seeded from the oracle's initial `$0E00`/`$0E81`/`$0E80`/`$0E01` — not recomputed per frame.
(Caveat: `--checksort`'s active set used `$1B80 != 0` over idx 0..0xFF, which is the wrong gate —
the real sprites are the chain objects, not `$1B80` — so the "stateful" verdict should be
re-confirmed with the correct object set, but the intra-bucket head-insert is history-dependent
either way.)

## Upstream port: actor -> screen transform (DONE, byte-exact) — `CtActorScreenCoords`
The sprite-object screen coords the OAM build consumes are computed by C0/AB45..ABA1, now ported
to `src/render/oam.c` (`CtActorScreenCoords`) and validated: **`$0A00[idx]` = ((`$1800[idx]` >> 4) -
camX) & $1FF**, **`$0A80[idx]` = ((`$1880[idx]` >> 4) - camY) & $1FF**, where the camera origin is
**camX = (`$1D0A` << 3) + (`$1D87` & 7)** (tile scroll * 8 + fine scroll), **camY = (`$1D0E` << 3)
+ (`$1D89` & 7)**. `$1800`/`$1880` are the actor world position (sub-pixel; >> 4 = pixels).
`ct.exe --checkxform` validates it over the live sprites (the `$0E00`/`$0E81` chains): **720
coords over 180 frames, 0 mismatches** (X and Y). So the actor-position -> sprite-screen-coord
step is reproduced byte-for-byte; the OAM build now needs only `$1800`/`$1880` + the scroll regs
(not the oracle's `$0A00`/`$0A80`) for the position path.

## Next steps
1. Wire `CtBuildFieldOAM` (+ `CtActorScreenCoords`) into the C port's per-frame path (over a
   persistent OAM the caller owns, with the hide/clear of unused slots), once the field loop is ported.
2. Port the Y-bucket list **statefully**: RE the full caller C0/AA07 (the remove-vs-insert trigger
   + iteration order) with the correct object set, port INSERT/REMOVE maintaining the C-side
   `$0E00`/`$0E81`/`$0E80`/`$0E01`, and validate it tracks the oracle frame-by-frame.
## Upstream port: OBJ-assembly decoder (DONE, byte-exact) — `CtDecodeSpriteAssembly`
The sprite-frame OBJ assembly (the `$7F4802` template the engine consumes) is decoded by C0/CC22..
CDxx, now ported to `src/render/oam.c` and validated. The frame's per-tile **X/Y offsets** come from ROM
at the long pointer **`$D3` = bank `$1300[idx]` : (`$1380[idx]` + frame(`$0F01[idx]`) * 40)** — each
frame record is 40 bytes, the 4 tiles' offsets at +0x20 (X0,Y0,X1,Y1,...; X sign-extended to 16-bit,
the decoder's `$D3` is built by a hardware multiply frame*0x28 + base). The **tile#** is `$0D00[idx]
+ t*2` (sequential even tiles); the **attr** is `$0F81[idx] | $0D01[idx] | $0C00/$0C01[idx]` (`$0C00`
for tiles 0-1, `$0C01` for 2-3). `ct.exe --checkdecode` (over the live chains, walking): **1704
offsets / 120 frames — 0 X, 0 Y, 0 tile, 0 base-attr mismatches**. The only attr diff is the **0x10
position-based OBJ-priority bit** (prio 2->3 for the player on a foreground tile), applied later by
the C0/9B4D stage (already RE'd in the native field), not by the decoder. (Free-roam reached so this
is testable: `ctDriveScript` mashes A ~22x to player control — `ct.exe --movetest`.)

So the sprite OBJ-assembly chain is reproduced byte-for-byte: `CtDecodeSpriteAssembly` (ROM frame ->
template) -> the validated `CtBuildFieldOAM` (stage 1+2) -> `$7E0700`. The remaining oracle inputs
are now just: the **animation-frame timing** (`$0F01` — which frame to show; the anim-state update),
the per-sprite **setup tables** (`$1300/$1380` assembly ptr, `$0D00` tile base, `$0C00/$0C01/$0F81/
$0D01` attr — set at sprite creation), the **position** (`$1800/$1880` world XY from the movement
system, `$0F80` priority), and the stateful **Y-bucket sort**.

## Upstream port: actor movement integration (validated) — C0/AAFD..AB44
The actor world position is advanced from its velocity each frame. Entry C0/AAFD: `LDX $6D; LDA
$1B80,X; BEQ AB06` — the field sprites (`$1B80 == 0`) take the simple path AB06; `$1B80 != 0` takes
a different path (C0/AAC7). AB06: if the move counter `$1A01[idx] != 0`, integrate:
**`$1800 += sign_extend($1900)`** (X velocity), **`$1880 += sign_extend($1980)`** (Y velocity),
**`$1A01 -= 1`**. `ct.exe --checkmove` predicts frame N+1's position from frame N's pos+velocity
over the live actors: **139 same-step frames, 0 X / 0 Y mismatches**. The 16 step-boundary frames
(skipped) are where the input/AI handler issues a NEW move step — it resets `$1900`/`$1A01`, so the
velocity is no longer the captured one. That handler (input/AI -> a move step: direction -> velocity
+ counter, with collision) is the layer above and the actual player/NPC movement logic.

**Velocity handler (layer 2, C0/AD02..ADF2) — trig formula validated.** The velocity is
**vector/angle based**: it reads the per-actor **speed `$1A00[idx]`** and a **direction `$EE`** (an
8-bit angle 0-255, set by the caller), and computes **`$1900` (X vel) = speed × `$F800[dir+0x40]`**
(cos) and **`$1980` (Y vel) = speed × `$F800[dir]`** (sin), each the unsigned-magnitude product
`>> 8` with the sign applied after (the HW multiply is unsigned; `CPX #$80` gives the per-quadrant
sign). **`$F800` is a 256-entry signed sin table in ROM at `$C0:F800`** (file 0xF800), not WRAM.
Then a collision step (tentative pos `$1800 + vel` vs the `$7E7000` map) can clip a component.
`ct.exe --checkvel` validates the formula by consistency (no per-actor direction needed): every
moving actor's `(velX,velY)` must equal the handler's output for SOME direction. **1077/1166 lie
exactly on the speed×trig circle; the 89 that don't ALL have a zeroed component (collision-clipped)**
— so the trig formula is confirmed and the misses are the wall check.

**Direction angle (layer 3, C0/ABA2..AC68) — ported + validated byte-exact.** RE'd via a
multi-agent workflow with adversarial verification (which caught two formula bugs the first pass
missed). The move heading `$EE` is **atan2 of a (dx,dy) delta**: for the scripted move command
0xA0 (`C0:5129`, "move toward target"), `dx = tgtX - curX`, `dy = tgtY - curY` (target = the event
script operand `$7F2001[$1180[idx]+1/+2]`; cur = the high bytes of `$1800/$1880`). Then **`$EE =
quadrant_base(sign dx,sign dy) + F300[idx]`**, where: the quadrant base is `0x00/0x40/0x80/0xC0`
from the signs, with an **axis swap of the table row/col** in the `dx<0,dy>=0` and `dx>=0,dy<0`
quadrants; `F300` is a 32×32 atan2 brad table at ROM `$C0:F300`; and the index is **folded by a
per-bit magnitude dispatch** (bit6 set -> `>>2`, bit5 -> `>>1`, else `>>0`) to keep it in range.
This is now `CtMoveDirAngle(rom, dx, dy)` in `src/render/oam.c`. A persistent facing field `$1600,X =
F700[$EE]` (`F700` = a 256-entry angle->cardinal quantizer at ROM `$C0:F700`) is the 4-way shadow,
but it is **stale under the dominant move opcode 0xA0** (it is only rewritten by the directional
opcodes 0x97/0x99/0x9E/0x9F and the explicit-facing 0xA6) — so the velocity, not the facing, is the
valid frame-end shadow of `$EE`. `ct.exe --checkdir` validates the full chain end-to-end: for each
0xA0 actor it computes `$EE` from the target+position and checks `$1900/$1980 == speed·trig($EE)`,
latching the heading at each step-issue (the velocity is constant between recomputes): **60/60
samples exact, 0 mismatches.** So target -> atan2 -> velocity is reproduced byte-for-byte.

**Layer 4 (collision + move-command source) — RE'd via a second workflow (adversarially verified;
two premises corrected).** There are TWO independent collision systems (the premise "C0/5B95 reads
$7E7000" was wrong):
- **C0/5B95 = actor-vs-actor** (a one-tile box test ahead, by facing), the move command's
  "movability" test — NO tile map. Gated by `$1C80,$6D & 0x02` (OFF for the field NPCs in the trace
  -> 5B95 returns "movable" as a stub, so actor-vs-actor collision is dormant here). When enabled it
  scans solid active non-self objects (`$0F00` occupied, `$1100` bit7 = dead, `$1B01 & 1` = solid),
  and the facing handler (jump table @C0/5BF2 by `$1600` facing 0-3) sets carry (blocked) if another
  object is within `< $0100` sub-pixels (one 16px tile) on both axes and on the facing side. When
  blocked, the 0xA0 command does a **single `$EE += 0x30` nudge (NO retry loop)** and **always
  moves** (counter set unconditionally). (A subtlety for a byte-exact port: the directional `SBC`s
  run with carry uninitialized.)
- **Tile map `$7E7000`** (in the velocity handler) is read EVERY frame, but for these NPCs it feeds
  the **sprite-priority bytes `$0C00`/`$0C01`** (the ADA8 clip/border branch is the gated-off part,
  not the `$7E7000` read). cell = `((tileY<<8)|tileX) & $1D1E` (tileX/Y = world high bytes; mask
  `$3F3F` for 64x64; three planes `$7E30C0`/`$7E7000`/`$7E7040` = the runtime form of maps.py
  scene_props b0/b1/b2). The priority is `0x20` (prio2) normally, `0x30` (prio3, foreground) only
  when the sprite is **half-on a `bit 0x40` tile** — the C0/9B4D position-based-priority check
  already RE'd in `field.c footPrio`. `ct.exe --checkprio` confirms the structure: the non-fg cells
  match `0x20`; the bare cell-bit over-predicts `0x30` because the half-on gate is required (so the
  simple formula is necessary-not-sufficient). **This closes the loop with `--checkdecode`: the OBJ
  attr's deferred `0x10` bit IS this tilemap-driven `$0C00`/`$0C01` priority.**
- **Move-command source** = the per-object event-script VM (runner C0/5A93: IP `$1180`, opcode
  `$7F2001`, dispatch table @C0/5D6E; carry SET = advance IP). The 0xA0 target = static script
  immediates `$7F2001[IP+1/+2]`; speed `$1A00` set by opcode 0x89. **This is the same VM faithfully
  partly ported in `src/core/room/ct_vm.c`** (moveOp) — the C version uses host trig + has no collision yet.

So the field movement is fully mapped: layers 1-3 (integration, velocity-trig, direction atan2)
validated byte-exact; layer 4 RE'd (actor-vs-actor collision dormant here; tile map -> sprite
priority, the half-on gate = the existing field.c logic; move-source = the event VM in ct_vm.c).

## Integration: the field render path wired into the C-port frame (`--verifyframe`)
The validated render functions are now composed and wired into the C port's per-frame path (the
zelda3 lockstep model — `src/verify/ct_cpu_infra.c`: `g_ram` = the port's WRAM, copy-stub for un-ported
routines, verify `g_ram == oracle`). ⚠ **SUPERSEDED 2026-08-08 — `CtBuildFieldOAMFull` IS GONE.** It composed `CtActorScreenCoords`
(world->screen) + `CtDecodeSpriteAssembly` (anim frame + ROM -> OBJ assembly) + a placement of its own,
building the OAM from the upstream WRAM + ROM and reading none of the intermediate `$7F4Bxx`. That was a
COPY-STUB standing in for the record pipeline, and it carried the same two defects `CtBuildFieldOAM` did
(one OAM entry per object regardless of piece class, and a plain Y add where `C0/B788` clamps). Both
halves of the real pipeline are graded now — the emit by `--sweepdrain`, `C0/B309`'s stage-2 copy by
`--sweepstage2` — so `CtPortRunFrame` (`src/verify/main.c`) runs the real chain instead: copy-stub the upstream
into `g_ram`, then `CtAnimDrawPass` (the emit, which recomputes each piece's placed X and clamped Y into
the record) and then `CtBuildFieldOAM` (the copy). The emit-before-copy order is load-bearing: without it
the stubbed records would make `--verifyframe` a memcpy grade, which is why its report line now asserts
how many objects the emit ran on. `ct.exe --verifyframe` runs the oracle + the C-port frame in
lockstep over 180 frames and compares the OAM region of `g_ram` to the oracle: **0 mismatches —
byte-exact**. The position, OBJ offsets, tile, and base attr are all computed from the upstream WRAM
+ ROM; the only remaining oracle-fed input is the OBJ-priority bits (attr `0x30`), taken from the
assembly template `g_ram` holds, because the position-based-priority engine that caches them at
anim-decode time is not yet ported (the bare half-on logic is in `field.c footPrio`, but the
decode-time caching/timing is the un-ported part). So the **field-sprite render path is end-to-end
byte-exact in the C port** (writing `g_ram`), with one narrow copy-stub (the priority bits).

## The position-priority engine, fully RE'd (the attr `0x30` source)
The per-sprite OBJ-priority bytes `$0C00`/`$0C01` (which feed the OAM attr `0x30`) are set by the
velocity handler (C0/AD61..AE25), gated on `$0F80[idx]` bit 7:
- **bit 7 clear** (C0/ADD7) — fixed from `$0F80`: `$0C00 = ($0F80 << 4) & 0x30`, `$0C01 = $0F80 & 0x30`
  (so `$0F80` packs both priorities: bits 0-1 -> `$0C00`, bits 4-5 -> `$0C01`, bits 2-3 = the OAM
  group, bit 7 = this gate). **Validated byte-exact** — `--checkprio` matches every bit-7-clear sprite.
- **bit 7 set** (C0/AE0D) — tilemap-cell priority: `$0C00 = (($7E7000[cell] & 0x40) >> 2) | 0x20`,
  `$0C01` likewise from `$7E7040[cell]`; `cell = ((($1880+velY)>>8 << 8) | ($1800+velX)>>8) & $1D1E`
  (the tentative tile, C0/AD85..AD9E).
- A separate **half-on override** (C0/9B4D, writers at C0:9D62/9E06/9E11/9E1A) refines this for
  sprites straddling foreground tiles — its geometry is already in `field.c footPrio`. It did NOT run
  in the field-walk trace (it fires only when a sprite half is on a prio-3 tile).

**Why it can't be a stateless port (the `--checkprio` 94/606 residual):** `$0C00`/`$0C01` are
STATEFUL + event-driven — the velocity handler recomputes them only at a **step-issue** (when the
move handler issues a new step), from the tentative cell at THAT frame, and they persist between
steps; idle sprites keep an init/last-move value. The OAM attr then uses the copy that the **decoder
cached at the last anim-frame** (a second event timing). So a per-frame recompute matches only the
sprites updated that frame (the bit-7-clear fixed path, and bit-7-set sprites at their step frame) —
the residual is sprites carrying a stale value. Retiring the OAM priority copy-stub byte-exact is
therefore **coupled to the move-handler** (drives the step-issue `$0C00` update) **and the anim
engine** (drives the decode-time caching) — it is not a standalone function. The render path is
already byte-exact (`--verifyframe`) with that one narrow stub.

## Next steps
1. Port the move-step handler (input/AI -> `$1900`/`$1A01`/`$1A00`, with the 5B95 actor collision)
   and the anim-frame update (`$0F01`) + per-sprite setup — these drive the step-issue `$0C00` update
   and the anim-decode template caching, so porting them lets the priority engine above run statefully
   in C and retires the last OAM copy-stub (the attr `0x30`) as a side effect.
2. Port the stateful Y-bucket sort (`$0E00`/`$0E81`). Each step shrinks the copy-stub toward
   `g_run_without_emu` (oracle fully retired for the field sprite path).

## --sweepstage2 and class 3

`--sweepstage2` (src/verify/main.c, runSweepStage2) grades CtBuildFieldOAM but does not seed class 3, so `GRP[3] = 6`
(24 pieces, six groups of four, B5AF `LDA #18`) is ungraded there; a mutation of GRP to { 1, 2, 3, 4 } passes it.
`--sweepdraw` carries class 3 in its CLSPAT (with `T = cls + 1`, which is inert for class 3).

Seeding class 3 in the stage-2 sweep gives mismatches that are not transcription defects:

- The harness's `T = cls + 1` seed is not the cause: it feeds $1B00, which class 3's gate C0/C73A never tests.
  Most of the red cases go away when one class-3 object is seeded per case instead of three.
- The ROM's per-group OAM budget is small, and the object loop does not check it (only the hide tail carries the
  bound; C0/B2D3 / B2E9 / B2FF): group 0 is $0770..$089F (76 entries), group B $08A0..$08FF (24) and group C
  $0710..$076F (24). One class-3 sprite (24 pieces) fills group B, so a seed with two group-B objects makes the ROM
  write past $08FF into the high table at $0900, which the port's `m + 3 < 512` backstop declines to do. That
  mismatch is an over-subscribed seed.
- The records agree: $7F:4BC0[0..0x280] and $7F:4F00[0..0x90] match between port and oracle on a failing case, so
  the class-3 emitter (C0/C73A, ctOamEmitClass3) and the B701 arms agree.
- The copy agrees: C0/B62A-B64F is `LDA $7F4BC0,X / $4BC1 / $4BC6 / $4BC7` through the $2180 port, `ADC #0008` per
  piece, 24 iterations, as in CtBuildFieldOAM. The three high arms (B5CB / B6AA / B653) read the same six sources
  and differ only in cursor ($0181 / $0185 / $0189 = $0907 / $091A / $0901), which the port's highOff
  { 0x07, 0x1A, 0x01 } matches.

What is left is ordering: the harness runs all the B701 releases first (CtAnimDrawPass) and then the copy, while
the ROM's B309 interleaves release and copy per object. A release that rewrites a later object's $1700,X is
invisible with one class-3 object and fatal with two; the first divergence is always the second class-3 object's
first main byte. To reproduce, restore a 6-row CLSPAT with the T table (1/2/3/6) and a per-group capacity guard.

## C0/B309's stage 2 is a copy, and CtBuildFieldOAM's walk does not see B701's refusal

**The copy.** C0/B309's stage 2 copies records that C0/B788 (ctOamEmit in move.c, `--sweepdrain`) already placed; it
computes nothing:

```
B369  LDA #04 / STA $01C9        the piece count: 04 (class 0) / 08 (B42D) / 0C (B510)
B34F  LDX $01DB / STX $81        $2181 = the group's main cursor; the bursts stream through the $2180 port
B36E  LDA $7F4BC0,X / STA $80    the piece's X   (+0, placed)
B374  LDA $7F4BC1,X / STA $80    its Y           (+1, clamped)
B37A  LDA $7F4BC6,X / STA $80    its tile        (+6)
B380  LDA $7F4BC7,X / STA $80    its attr        (+7)
B386  TXA / ADC #0008 / TAX      the next 8-byte piece record
B390  DEC $01C9 / BNE ->B36E
```

The Y in +1 is the clamped one (ctOamEmit's clamp rules); a plain `objY + yoff` agrees with it only while the clamp
does not bind, so stage 2 must copy rather than recompute.

**One entry per group of four pieces.** C0/B309's first dispatch is on the sprite class (B316 BEQ ->B329 / B31C BRL
->B3DF / B323 BRL ->B4B8 / B326 BRL ->B5AF), and each class body carries its own advance: `B35D ADC #0010` for 4
pieces, `B421 ADC #0020` for 8, `B504 ADC #0030` for 12 and `B619 ADC #0060` for 24, with one, two, three and six
high-table bytes (B341, B3FB, B4D4, B5CB). The group count is 1 / 2 / 3 / 6, not `(class & 3) + 1`: class 3 is 24
pieces (B5AF `LDA #18`). Class 2's third high destination is $7F:4B40 (below the record window), class 3's fourth
$4B41 and its last two $4F80 / $4F81; C0/B5CB pushes $4F81/$4F80/$4B41/$4B40/$4F01 and loads $4F00, the same six
C0/C73A writes.

**What `--checkoam` checks.** With the values passed through, `--checkoam` checks the addressing (which piece lands at
which OAM byte, which high byte at which slot, how many entries per object), not the placement math, which
`--sweepdrain` covers where the ROM keeps it. `--sweepstage2` checks the addressing on synthetic records in which
every byte is distinguishable.

**CtBuildFieldOAM is a model, not the renderer.** Only src/verify/main.c calls it (`--checkoam`, `--verifyframe`,
`--sweepstage2`); the field renderer draws from the actor list through field.c's drawSprite(). C0/B309 opens with
`JSR C0/B701 / BCC ->B30F / RTS`: an object whose arena release is refused emits nothing. CtAnimDrawPass models that
(it advances the cursors only on the CLC arm and counts the rest in gCtDrawSkipped), but CtBuildFieldOAM walks the
$0E00/$0E81 list a second time and emits every object. Once any object is refused, every later object lands at the
wrong cursor. On `--sweepstage2` with three class-3 objects seeded, the chain links, $1700, $1B00 and the
$7F:4BC0 / $7F:4F00 windows match the oracle, yet the ROM emits obj02 then obj06 while the model emits obj02, obj04,
obj06 (the ROM refused obj04).

A per-object accept flag published by CtAnimDrawPass would break every caller that does not run the draw pass first
(main.c's call sites run none), and calling C0/B701 again from the model would release the arena twice. The ROM has
one walk that releases and emits per object; the fix is to rejoin the two walks, a structural change to the render
path. Until then class 3 stays out of `--sweepstage2`'s seeds (see "--sweepstage2 and class 3" above).

## C0/ABA2, the field heading builder

Eleven in-bank callers (4D46 4FAB 503D 50EA 516D 51F1 5281 5326 53CA 54B6 55E6), no long calls. It takes no arguments:
it reads the four bytes its callers stage first ($01F0 = current X, $01F1 = current Y, $01F2 = target X, $01F3 = target
Y; C0/5129 at 5140/5147/514C, op 0x96 at 4F71/4F78/4F7F/4F84) and writes the heading to $01EE.

The quadrant is chosen by an unsigned borrow, not a signed compare: `LDA $F3 / SEC / SBC $F1 / BCC` branches on
"target < current" as unsigned bytes. At the map wrap a signed delta disagrees: target $00 minus current $FF borrows,
while `(int8_t)($00 - $FF)` is +1, so the two would aim 180 degrees apart.

It writes $01EF (`STZ $EF`: callers re-read $EE as a 16-bit word), $01F6, $01F7, the 16-bit pair $01F4/$01F5 and $01EE.
Two of the four quadrant arms swap $01F6/$01F7 through the accumulator's B half (XBA), which folds the circle down to
one octant of the table. On the -Y / +X path $01F7 is written twice (|dY| at ABCE, then dX at ABE8). The scale
selector `BIT #$40` is an immediate BIT, which sets only Z. `TAX` moves the full 16-bit index (the callers leave X
16-bit); every arm caps it at $3FF, inside the 1 KB table at $C0:F300. `ct.exe --sweepaba2` checks the routine.

## Stage 1 of the OAM renderer: the sprite data in production (2026-11-17)

The user's decision (2026-11-17): draw the field's sprites from OAM + VRAM + CGRAM, in stages, with each OAM entry
tagged with the object, frame and piece it comes from so the mods (the frames between, the widescreen, other art) keep
an object to work with. Stage 1 builds the data in production and grades it against the cartridge; the drawer does not
change yet.

- **The OAM mirror.** C0/B309's stage-2 copy now runs inside CtAnimDrawPass's walk, on the CLC arm of the B701 gate
  (obj_draw.c ctOamStage2Copy): the records at `$7F:4BC0 + $1700,X` to the group's main cursor (X, the clamped Y, the
  tile, the attribute; 4 / 8 / 12 / 24 pieces), one high byte a group of four from `$7F:4F00,X` (+ `$4F01`, `$4B40`,
  ...). A refused object emits nothing and the next takes its cursor -- the defect of CtBuildFieldOAM's second walk
  ("C0/B309's stage 2 is a copy" above) does not exist here. CtFieldOamTag(entry): object, the frame the
  record set holds (by `$1700,X`, not the object's last template: C0/CB0A writes records too; a 24-piece sprite's is
  always 0, C0/E12A's), piece; -1 for an entry the stale-tail loop hid.
- **C0/B262** (C0/286C's `289B JSR C0/B262`): `LDA #E0 / STA $0701 / $0705 / $0709 / $070D`, entries 0-3 off the
  screen on a location load and the menu's reload (ct_vm_tick.c CtSceneOamHideLow). The draw pass never writes them; the
  overworld (C2/0DD3) and a fight do.
- **The OBJ tiles** were already uploaded into the field's VRAM image (obj_load.c ctVramDma -> g_ctVramSink), but from
  chips the drain's blit staged out of an EMPTY sprite heap: ct_vm.c loadGfxMirror decompressed each sheet only to
  measure it. It writes the sheet at `$7F:$71` now (C0/466B's `JSL C3:0002`, `$0305` = 7F).

The grade: tools/field_objdata_cmp.py (both sides' WRAM and VRAM dumped on every frame of a window: the oracle's
PEEK_SHOTS_SIDECARS, Belthasar's new CT_DUMPLIST / CT_DUMPLIST_AT; the port's VRAM image seeded from the cartridge's at
the leg's start, CT_SEED_VRAM, test surface only). WRAM and VRAM compare on the same frame with the port's dump a tick
on (`--off -1`); at `--off 0` every window differs. MEASURED, exact on every frame: leg 12 f2080-f2110 (the sparkles
whose picture still differs by 2 px: the data is the cartridge's, the drawer is not), leg 11 f3250-f3340, leg 26
f7210-f7290 (from f7200), leg 127 f390-f440 (from f380), leg 63 f594-f605 (after a load). OPEN: leg 63's object bob
a frame apart every 14-15 frames (`$07F1`), and its load frames f584-f589 (black). Checks: field-objdata-*.

Stage 2 (not started): a field OBJ renderer drawing these entries with the PPU's rules (priority, the per-line limit,
the colour math), each piece carrying its tag; the widescreen's side objects keep their own path (field.c "The
widescreen's own objects").

Found by the checker on its first wider run (2026-11-17): leg 45 f90 on, entries 32-35 with the vertical flip set in
the port -- op 0x83's slot store `$0D00,X` is a word (C0/47AD REP #20 .. 47C6), the port stored a byte and kept the last
room's `$0D01,X` (80). Fixed, check leg-window-enemy-slot-store-is-a-word. Still open in that window: entries 36-39, one
object on another frame (tiles 08-0E in a column on the cartridge, 40-46 in a square in the port). Other windows read:
legs 17 (f300, f1500), 21, 29, 57 (f300), 105, 113 exact on every frame; 57 f1500 entry 36 and 86 f300 entry 32 + tiles
differ, not read.

...and leg 57 f1500 (and leg 45's entries 36-39): the enemy loader also stores the template base (C0/47C2 STX $D9 ..
47D7 STA $1700,X = slot * 32), which the port never wrote -- the enemies kept 0000, the lead's base, and one of them took
the lead's place in the mirror. Fixed (ct_vm.c loadMonMirror); legs 57 f1500-f1560 and 45 f90-f160 exact on every
frame; leg 86 f181-f300 exact but for its load frames f261-f264 (the port's C0/286C runs at the fade-in's first frame).

## Stage 2: the field drawn from the OAM mirror (2026-11-17)

field.c fieldOamDraw -- THE DEFAULT since 2026-11-17 (the sheet drawer behind CT_OAMRENDER=0
was removed 2026-12-22; a location with no script, or a run with no ROM image, shows the map alone). The flip
came when, with it on, the whole suite passed (1094 of 1095, the one an input count), the 140 playthrough legs equalled
their pins, and the demo differed from the sheet drawer's picture only at f4217, where it is the nearer to the
cartridge. Entries 127..0 of `$7E:0700-$091F`, their tiles from the
VRAM image plus the upload queue the same NMI sends with the mirror (the port flushes that queue at its next tick's
head), the colours from CGRAM row 8 + the attribute's palette; every pixel through spritePixels, drawSprite's own rules
(the BG priorities, the window, the sub screen, the front mask, the frames-between tags). Each entry's tag names the
object for the frames between and the window clip. Picture row p is the PPU's line p + 1 and shows sprite row p - Y.

What it needed beyond stage 1, each measured:

- THE PER-LINE LIMITS (snes/ppu.c ppu_evaluateSprites, the oracle's): per line the first 32 entries in range from
  index 0, then at most 34 slivers fetched from the last kept entry back -- the lowest indices lose theirs first. Leg 12
  line 51: 18 entries, 36 slivers; entry 6's two dropped (the 2 px of f2101 / f2102 the asset drawer never matched).
- AN ENTRY WITH Y >= 224 shows only the rows that wrap past line 255 onto the top: it stands at Y - 256. (Leg 122
  f61500 + 24: a figure cut at the top edge, 102 px before.)
- C0/E12A, a class-3 sprite's staging (obj_load.c CtObjStageBig, from the enemy loader): frame 0's 96 chips to $7F:3800,
  their DMA to VRAM word $0400, the 24 live records. The attract's Dragon Tank tail: 723 px -> 0.
- C0/CB0A, the drain's twin at the end of the battle epilogue (obj_load.c CtObjRebuildLive): the live records of the
  object's current `$0F01` into `$7F:4BC0 + $1700,X`, `$1B00,X = $80`. The port stamped `$1B00` only.
- THE FIGHT'S LAST POSE IN THE SLOT -- a MODEL (obj_load.c CtObjFightPoseTiles): the battle's animator uploads each
  combatant's pose into the slot the field gave it, and the field draws from there after the return (C0/CB0A uploads
  nothing), so the slot holds the chips of the last pose, the `$9907` the epilogue copies to `$0F01`. The port's fight
  writes no VRAM: the epilogue puts those chips (the class-0 blit, two $0100-byte uploads) into the VRAM image only.
  MEASURED: leg 26 after its first fight, f4690-f4693, the tiles in use 807 bytes apart before, exact after (from f4694
  the port's drain is a frame early: the known offset of that fight's exit). Classes 1 and 2 the same way, with their
  own drain's staging of the frame (class 1: CF21's 32-tile run and CFA8's upload; class 2: phases 0-2 by its `$0D00`
  geometry, D848 / DB07). MEASURED: the attract's bridge (loc 0AD) after its fight, port f4213-f4214 against the
  cartridge's f2148 -- obj 12, class 1, frame 04, slot 080: the tiles in use 195 words apart before, exact after.
- C0/0715's DRAW PASS on the return: C0/0304 sets the three stale marks to their groups' ends ($017B = 08A0, $017D =
  0900, $017F = 0770) and C0/0715 runs the two epilogues and `072B JSR C0/B271`, so the mirror is the field's again from
  the return's first frame, the fight's entries hidden. The port's mirror kept the fight's table (tiles C0-CE,
  attribute 30) until its main loop's first pass. The attract after its 07D fight (port f7154 / the oracle's f5087): the
  visible entries and the tiles in use exact after.

Test surface with the switch on: a WRAM image carries no VRAM, and the OAM path takes its tiles from VRAM, so every
WRAM-seeded run needs the seed's VRAM too. playthrough.py, frame_region_cmp.py and leg_window_cmp.py pass it
(CT_SEED_VRAM = the peek's `.vram`); a run with CT_AUDIO_SEEDSTATE takes it from that state (field.c, "[seedstate] VRAM
from the state"); menu_audit_cmp, nmi_cgram_cmp, e5_copy_cmp, gate_transition_cmp and tutorial_cmp through
`ctlib.lake.seed_vram_env` (the CTLS payload's VRAM, at 131537: byte-equal to the oracle's `--peek .vram` on two states).
With it the 10 seeded checks that failed with the switch on pass. The demo (17 attract windows): identical on both paths.
CT_SEED_VRAM also takes the oracle state itself (CTLS: its VRAM at the payload's 131537) and is read only while the
renderer is on (field.c fieldSeedVramFromEnv, for --loadwram and --battletest): a check seeded from a recipe's WRAM image
gets its tiles from the recipe's state of the same frame (fields 5 and 439: the picture equal on both paths with it, 773
and 652 px apart without). The port's own F5/F9 state (CTFS) ends with the field's VRAM image (fieldStateSave: "VRAM",
u32 0x10000, the words), and a load takes it back when it is there; a CTFS fixture is made with the recipe state's VRAM
(tools/fixtures.py, kind ctfs). The attract's Epoch jump from such a state: the motion check's line equal on both paths.
The 67 checks seeded from a WRAM image whose recipe (or capture) also has the same frame's state pass it as CT_SEED_VRAM
(inert with the switch off), and two states were added by recipe for the two that had none (chest_loc315_below,
forest_seek_pre). menu_shell_cmp / menu_resume_cmp give their port the state's VRAM too; field_objdata_cmp runs its port
with the switch on (it reads CT_SEED_VRAM, and the switch changes no data).

A CRASH the OAM path found (2026-11-17): spritePixels' stencil (a priority 0/1 pixel losing to BG1/BG2 shows the map's
pixel) read the map buffer at camera + pixel without the map's wrap, and the ending's stars over loc 05A (FF 2E, the
camera past the map's edge) read past the buffer -- an access violation at f9251 of the ending's drive; the Day of
Lavos the same. It reads as the BG draws now (fieldBaseAt's wrap); both checks pass with the switch on, the ending's
whole picture the cartridge's.

THE FIGHT'S ENTRY SHIPS THE UPLOAD QUEUE (2026-11-17, found by the switch on the attract's 087 fight; a data fix on
both paths). C0/024C runs `JSR C0/0617`, `JSR C0/038F` (whose C0/EC60 frame waits the port does not port) and
`JSR C0/0918` (the object page `$0920-$1DFF` to `$7F:2000`). The field NMI those waits wait on ships the OBJ upload queue
the last drain filled (C0/EB8C `JSR C0/B1B2`, `B201 STZ $A0`), so the saved page holds `$09A0 = 0`. MEASURED on the
cartridge (087, f7201-f7202): the drain appends `[0200<-7F:3800 | 0300<-7F:3900]` (C0/CCAC), the NMI's B203 zeroes the
queue, C0/0927's MVN saves `$7F:2080 = 00`. The port saved 01 and C0/0905 put it back on the return: the next tick's
flush uploaded the pre-fight pose (`$7F:3800`) over the fight's last one -- Lucca, 11 frames, 575 px with the switch on;
with it off the same stale upload reached the VRAM image only. field.c runs the flush before its C0/0918 copy now: the
087 box 256/256 on both paths, and the whole demo differs between the two paths only at f4217 (the bridge's
pre-existing event, where the OAM path is the nearer).

THE WIDESCREEN'S SIDES (a mod): the ROM latches objects two tiles past the window and emits their pieces with a 9-bit X
(screen x 270 = X 14 + bit 8, -242 to the PPU), and fieldOamDraw drew only the 256 view, so an object across the
view's edge lost its outer part (scene 5 at f600: 1191 px of the sides). In a picture wider than 256 a piece left of
the left side is the right side's (X + 512) and the side columns draw outside the per-line evaluation; scenes 5, 5 at
its left edge, 6 and 112: the 16:9 picture equal on both paths, sides included. The vanilla 256 picture is untouched.

The suite with the switch on (lab, 2026-11-17, before the fixes above): 1084 pass, 10 fail -- the ending, the Day of
Lavos, the menu shell, the chest, the forest glide and GATO's won sequence are fixed since; the two checks that print
the sheet drawer's own counters (`[iris]` / `[pcprio]`: field-scene8-gate-portal-draws-inside-window,
field-gate-lead-pc-obeys-its-priority-byte) ran it explicitly (CT_OAMRENDER=0) until 2026-12-22, when fieldOamDraw got
its own census (CtObjCensus) and they moved to it -- the OAM path's window and priority at
the Telepod are graded by the transition and arrival checks against the cartridge; rom-free-no-dump-gate pins the
demo's picture hash, which changes at the flip (f4217); the playthrough legs with the switch on: every leg read so far
equals its pin.

## Source notes (moved out of the source, 2026-12-10)

From `src/app/field.c` (the sprite drawers).

* **A fight's sprites as sub pixels (`g_bObjSubPrio`).** The field's TM / TS / CGADSUB stand through a fight outside the
  HUD's lines, so a fight's sprites are the same OBJ layer under the same screens. MEASURED, the rule's cartridge,
  Magus's castle loc 1BF (playthrough leg 95: TM 1D, TS 19, half-add of the sub screen): the Vamps and Marle's head are
  seen THROUGH the mist, BG3's priority tiles.
* **A fight's boot draw is mixed once.** A boot draw's pixel goes to plot(), which makes it the sub pixel itself (since
  2026-12-23 the boot's entries are the fight's pieces, which know no other way). Mixed in spritePixels too, the sprite under BG3's priority tiles took the main pixel twice --
  (BG3 + (BG3 + OBJ) / 2) / 2. MEASURED on the rule's cartridge, playthrough leg 65 (loc 091's ambush, the upload
  f253-f312): the girl's cells (OAM 28 / 30, palette 6, priority 2) under the mist are (OBJ + BG3) / 2 -- (90, 41, 24) at
  (125, 150) from OBJ (132, 24, 0) and BG3 (49, 57, 57) -- where the port drew (66, 49, 41); Lucca's cells the same (342
  px a picture through the boot).
* **drawSprite's colours (`shadowRow`).** The ROM draws OBJs with CGRAM, fed from the WRAM shadow (OBJ palette `slot` =
  16 BGR555 words). Every writer meets there: the allocator's 24-byte claim/share upload (C0/71BC/724B/72E3, colours
  1-12 = the $E4:0000 record the asset was baked from), op 0x88's inline blob (C0/49F8, any colour index: Manoria's flame
  blue at 2-6, Frog's weapon row at 13-15), the $C2 party epilogue's weapon rows (C2/8358 -> $21BA/$21DA/$21FA). The
  baked palette carries only the record's 12 colours and pads 13-15 black. `shadowRow` = the 32-byte row for the object's
  slot ($0F81,X >> 1) on the live page $7E:2300 (+ slot*32), the one the NMI uploads: the per-frame effect records
  (FD/E39C, src/core/room/objslot.c: op 0x88's fades, scales and the FD/E532 rotation) write only that page; every other writer
  puts the same bytes on both pages (the allocator's two MVNs, the blob's two, C0/48C0's restore, C0/70E9's whole-page
  copy at the load). Colour 0 is transparent regardless.
* **A row of zeros is the row: fifteen black colours.** A colour record's fade-in starts there -- MEASURED on the rule's
  cartridge, playthrough leg 127 (the Blackbird's wing, loc 16B, the Golem Boss, object $2A): the allocator uploads its
  row `$2340-$235F` on f406 (C0:730D), the record zeroes all of it on f410 (FD:E699) and takes its first step on f413
  (`$2344` = 2104); the pictures show the black circle it stands on, and nothing of it, until then. The drawer used to
  keep the sheet's baked colours for a row with colours 1-15 all zero (`no image to upload from`): the boss in full
  colour for three pictures before its fade from black (1676 px each). Only a caller with no row keeps the sheet's.
* **Stage 2, the per-line limits (fieldOamDraw).** Stage 2 was the user's decision of 2026-11-17 and is on by default
  since then (the default flips once the pictures are the cartridge's wherever the sheet drawer's were -- the suite, the
  140 playthrough legs and the demo). Each entry's tag keeps the frames between on their object (CtMotSprite) and the
  window clip on its object's rule. The limits: a range over means the rest are not drawn there; the slivers are fetched
  each entry's left to right. MEASURED on the rule's cartridge, playthrough leg 12 (the Gate's room, the five sparkles):
  line 51 holds 18 entries and 36 slivers on f2100-f2101; entry 6's two are dropped and the sprite under it shows (the
  cartridge's OBJ layer alone: 212184 at (126,51) on f2101, EFE742 at (133,51) on f2102) -- 2 px the asset drawer and
  this pass drew from entry 6 before the limit.

* **The return's draw pass, as the host comments had it** (`src/app/field.c`). C0/0304-0311 (`LDX #0900 / STX $7D`, `#0770
  / $7F`, `#08A0 / $7B`): the draw pass's three stale marks set to their groups' ends, so the pass hides every entry
  the fight left in the OAM mirror; and C0/072B `JSR C0/B271`, the pass itself, after the two epilogues (C0/0715 =
  0723 JSR C0/076B / 0726 JSR C0/0871 / 072B JSR C0/B271): the mirror is the field's again from the return's first
  frame, the objects on the frames the epilogue gave them. MEASURED on the rule's cartridge, the attract after its 07D
  fight (the oracle's f5087): the mirror's default group holds the field's Hench and party (tiles 40-4E, attribute
  24); the port's still held the fight's own (tiles C0-CE, attribute 30) until its main loop's first pass.

Detail that stood as comments in `src/core/room/move.c`, verbatim; the code keeps the ROM reference and points here.

* `src/core/room/move.c`, above `int gCtDrawSkipped;   // objects the B701 gate refused (SEC) on the last pass -- see --sweepdraw`:

  ```
  ---- C0/B271: the draw pass, ported for the arena lifecycle ----
  Its per-object body C0/B309 opens JSR C0/B701 / B30C BCC ->B30F / B30E RTS, and C0/B701 is the engine's only arena
  release (and the only stamp of $1B00,X = 0x80), so a host that runs the movement and the drain without this pass
  exhausts the pool.
  Ported: the per-group cursor init (B271-B2A3), the bucket walk high to low (B2A5-B2C2), the B701 gate, stage 2's
  cursor bookkeeping (B341 / B397 / B3BB; the group by $0F80,X & 0x0C: 0 -> $0181/$01DB, bit 2 -> $0185/$01DD,
  else $0189/$01DF), and the three hide-the-stale-tail loops (B2C4-B306).
  Not ported here: the OAM bytes. Stage 2 copies them through $2180 from the $7F:4Bxx and $7F:4F00 records;
  src/render/oam.c's CtBuildFieldOAM models that copy (`ct.exe --checkoam`), so the buffer is not written here.
  `unresolved` (may be NULL) counts objects whose B701 gate could not be decided; every class returns a derived
  carry, so it stays 0 unless a new undecidable case appears.
  ```

* `src/core/room/move.c`, above `static int16_t g_ctOamTagObj[128]; static uint8_t g_ctOamTagFrame[128], g_ctOamTagPiece[128];`:

  ```
  C0/B309's stage 2, the copy (oam.md "C0/B309's stage 2 is a copy"): for an object the B701 gate accepted, its records
  at $7F:4BC0 + $1700,X go to the OAM mirror at the group's main cursor through the WRAM port -- B36E `LDA $7F4BC0,X` (the
  placed X), B374 `LDA $7F4BC1,X` (the clamped Y), B37A `LDA $7F4BC6,X` (the tile), B380 `LDA $7F4BC7,X` (the attribute),
  4 / 8 / 12 / 24 pieces by class (B369 / B42D / B510 / B625) -- and one high byte a group of four to the high cursor
  (B341 $7F:4F00,X; B3FB + $4F01; B4D4 + $4B40; B5CB + $4B41 / $4F80 / $4F81). The same bytes src/render/oam.c's model writes
  (`--checkoam`, `--sweepstage2`), but in the walk that releases: an object B701 refuses emits nothing and the next one
  takes its cursor, which the model's second walk could not see. Each main entry written is tagged with the object, the
  frame its template holds and the piece (CtFieldOamTag): what a renderer that draws the mirror needs to hand a piece to
  a mod (the frames between, other art) as the object it belongs to.
  ```

* `src/core/room/move.c`, above `static const int ENT[4] = { 1, 2, 3, 6 };               // B341 / B3FB / B4D4 / B5CB`:

  ```
  The stride is per class: B309 dispatches on the class first (B316 BEQ ->B329 / B31C BRL ->B3DF / B323 BRL
  ->B4B8) and each class body has its own priority arms. Group-0 arms: class 0 (B341) writes one high byte
  ($7F4F00) and advances by $10 (B35D); class 1 (B3FB) two ($4F00/$4F01) and $20 (B421); class 2 (B4D4) three
  ($4F00/$4F01/$4B40) and $30; class 3 (B5CB) six ($4F00/$4F01/$4B40/$4B41/$4F80/$4F81, as C0/C73A) and $60
  on all three priority arms (B619 / B6A1 / B6F8). So the entry count is 1/2/3/6 by class.
  ```

Detail that stood as comments in `src/core/room/ct_vm.c`; the code keeps the ROM reference and points here.

* **The load hides OAM entries 0-3 (THE LOAD HIDES ENTRIES 0-3)** (`src/core/room/ct_vm.c`, above `void CtSceneOamHideLow(CtScene* sc) {`):

  ```
  C0/B262, in C0/286C after the sweep (289B JSR C0/B262): `LDA #E0 / STA $0701 / $0705 / $0709 / $070D` -- OAM entries 0-3
  off the screen. The field's draw pass never writes them (its group cursors start at $0710 / $0770 / $08A0); the
  overworld's (C2/0DD3) and a fight's do. MEASURED on the rule's cartridge, playthrough leg 63 (`--monitor 7E0701:1
  --writer`): the overworld writes `$0701` from f74 (5F / 5E); the location load into loc 087 hides it on f586 (C0:B267);
  the port left the overworld's entry 0 in its mirror (tools/field_objdata_cmp.py: f700 on). (THE LOAD HIDES ENTRIES 0-3)
  ```
