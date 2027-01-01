# The live VM's op gaps: what move.c's graded runner ran and ct_vm.c stepped over (2026-10-08)

The tent of horrors' hostage (op 0x72, disasm/notes/tent_hostage_local_inc.md) was one op of a class: `src/core/room/move.c`'s
`CtFieldRunnerOne` -- the byte-exact runner `--sweepops` micro-executes against the ROM -- carried a body that the LIVE
event VM (`src/core/room/ct_vm.c`: `step()` / `applyEffect()` / `moveOp()`, and the init pass `runFunc()`) either did not have
or paraphrased. A missing arm is not a hang: both runners advance the IP by the op's length (`opLen`) when nothing
claims it, so the op is skipped with no effect and `CT_VM_UNHANDLED=1` (which reports only an IP that did not move)
prints nothing.

## 1. Method

1. The set: every `case 0xNN` of `CtFieldRunnerOne`'s main switch (218 labels; 0x93/0x9A/0x9B appear only inside op
   0xFF's sub-switch and are not ops of this runner).
2. For each, the live VM's arms: `op == 0xNN`, ranges, `case`, the shared-family calls, `pcSprite()`, in `step()`,
   `applyEffect()`, `moveOp()` and `runFunc()` separately (the init pass is its own runner: C0/58ED dispatches
   through the same table C0/5D6E as the event runner, `5910 JSR ($5D6E,X)`, and ignores the carry, `5913 BRA`).
3. Where both have an arm, the effect compared op by op: WRAM bytes vs a C field only, 8 vs 16 bits, literal vs
   variable operands, the carry (the visit's end), and the operand range the shipped scripts actually use.
4. Sites: every object's 16 fn pointers of every parseable scene script, walked with `assets/script.py iter_ops`
   (shared code counted once); a site is INIT when it lies on fn0's walk before its first `00`.

## 2. The table

ROM = the C0/5D6E handler. "move.c" = what `CtFieldRunnerOne` did; "live before" = ct_vm.c before this change.

| op | ROM | move.c | live before (step / init) | sites (init) | action |
|---|---|---|---|---|---|
| 0x1C | C0/654E | result word := global word | step: NONE (skipped) / init: ok | 2 (2), loc 055 | CtVmResultFamily |
| 0x19 | C0/653B | $7F0A80,X := local WORD | step: C field `result` only, 8-bit / init: ok | 104 (35) | CtVmResultFamily |
| 0x1A | C0/6568 | CASE on $7F0A80,X low byte | the C field | 758 (122) | CtVmResultFamily (reads WRAM) |
| 0x20 | C0/658F | local := $7E2980 (the lead's id) | NONE / NONE | 8 (1): 040 08F 0FF 124 147 1B2 | CtVmObjQueryFamily |
| 0x23 | C0/65F8 | local := object's $1600 | NONE / NONE | 4: 086 087 10C 127 | CtVmObjQueryFamily |
| 0x24 | C0/661F | local := slot's $1600 | the C facing / NONE | 7: 005 013 03F 0D6 0F4 1A9 | CtVmObjQueryFamily |
| 0x27 | C0/662C | branch if object's $0F00 = 0 | NONE / NONE | 21: 0B0 111 112 170 171 175 1BE | CtVmObjBranchFamily |
| 0x28 | C0/6655 | branch on the object's screen box | NONE / NONE | 6: 16B | CtVmObjBranchFamily |
| 0x30 0x31 | C0/66B2 / 66BC | branch on $00F8 bit 1 / bit 7 | NONE / NONE | 6 + 3: 10C 111 139 13A | CtVmPadBranchFamily |
| 0x3B 0x3C | C0/6719 / 6724 | branch on latch $0150, TRB | NONE / NONE | 0 | CtVmPadBranchFamily |
| 0x34-0x39 0x3F-0x44 0x47 | C0/66C6..6788 | pad branches, drain line | paraphrases (equal) / 0x47 only | -- | CtVmPadBranchFamily (one body) |
| 0x29 | C0/3E84 | staff-roll caption: font, $C800 fill, $0BE9, $0BE1 | NONE / NONE | 68 (64), 37 scenes | CtVmCaptionFamily |
| 0x2A 0x2B 0x32 | C0/3ED6 / 3EDE / 3EE2 | $0154 \|= 04 / 08 / 10, CLC | yield, NO effect / NONE | 87 + 54 + 115 | CtVmCaptionFamily |
| 0x2C | C0/3EE6 | $1D8F/$1D91 = op*8, CLC | yield, NO effect / NONE | 12 | CtVmCaptionFamily |
| 0x2F | C0/3F12 | $0BE3/$0BE4 | NONE / NONE | 102 | CtVmCaptionFamily |
| 0x33 | C0/3711 | $0154 \|= 80, $0F81, 2x24 palette bytes from $E4 | NONE / NONE | 80 (76): 026 050 1D0 | CtVmPalOp33 |
| 0x7F | C0/6D09 | local := $FE00[++$F8] | ok (paraphrase) / NONE | 25 (11): 005 0E6 1B2 ... | CtVmRandOp7F |
| 0xE6 0xF4 | C0/3DF4 / 3D84 | layer drift / auto-scroll | ok (paraphrase) / NONE | 306 + 127 (1) | CtVmScrollFamily |
| 0x0B | C0/6269 | $1000 \|= 80; CLC when the target is ITSELF | no yield / C field only, no $1000 | 526 (409); self 290 | CtVmObjEnableFamily + yield |
| 0x0A 0x0C | C0/6254 / 6282 | kill ($1100, $1A81) / unpause | ok / C field only (0x0A no $1A81, 0x0C no $1000) | 843 (607) / 194 (5) | CtVmObjEnableFamily |
| 0x89 0x8A | C0/4B49 / 4B58 | $1A00,X | C field `mspd` only (no $1A00) | 2779 / 4 | CtVmSpeedFamily |
| 0xB8 | C0/3557 | $012B-$012D | ok / NONE (captureTable's C copy only) | 324 (324) | init: the three stores |
| 0xC7 0xC9-0xCE | C0/37xx-38xx | item / gold family | ok / NONE | C9 24 (12), CB 55 (1) | init: CtVmItemFamily |
| 0xCF 0xD0 0xD1 0xD3 0xD4 0xD7 0xF8-0xFA | C0/388D.. | party gate family | ok / NONE | D3 127 (34), D4 127 (26), CF 44 (15) | init: CtVmPartyGateFamily |
| 0xE4 | C0/3D97 | tile copy | ok / NONE | 645 (2): 08D 0C6 | init: CtVmTileCopyE4 + the host's copy |

Checked and EQUAL (no action): 0x65/0x66 (the live `1 << (bit & 7)` vs the ROM's $FF20/$FF28 tables -- every shipped
operand is 0-7, where they agree), 0x4E (every site's bank byte is $7E), 0x12-0x16 (every shipped mode is below the
range where the ROM's wide compare differs), 0x8B/0x8C/0x8D/0x8E, 0x87, 0x84, 0x0D/0x0E, the loaders, 0x92/0x9C/0x9D
(moveOp), and the families already shared (poke, var grid, pointer read, arithmetic, local INC, anim, facing, colour,
items, party gate in step, screen fx, 7A, E4/E5 in step).

Left as they are, for the record: 0x21/0x22 read the C position (`fx`/`fy`) where the ROM reads $1801/$1881 -- its
comment explains why (the mover integrates `fx`); 0xD2/0xD3 in step are hand-derived arms with their own pins.

## 3. What the ROM shows these gaps cost (and what was measured)

- Loc 0E6 (the attract's robots): objs 18-22's fn0 is `7F 06 / 12 06 80 03 06 / 83 6A 03 / 10 04 / 83 69 03`. The
  cartridge under the rule (`--monitor --from boot`): at f7514-7515 $01F8 32 -> 37, local[6] E9 .. 2F, the five
  enemy ids $1125.. = 69 6A 69 69 6A = $FE00[33..37] (E9 70 DC CD 2F) through the `>= 80` test. The port loaded 6A
  for all five and its RNG cursor never moved at the load. Now it draws $FE00[2B..2F] from its own cursor
  (ids 69 69 69 6A 6A): the op is exact, the CURSOR is not -- it drifts from the boot (cartridge $01F8 = 11 at f50,
  the port 00; 0E6's load itself draws 32 before the init on the cartridge, 34 on the port). Open on its own.
  tools/attract_0e6_init_draws_cmp.py, check attract-0e6-init-draws-the-robots-from-the-rom-table-vs-rule-cartridge.
- Loc 0E2 (storyline 0x42) fn0 rebuilds the party (`D4 03 / D2 01 05 / D4 01 / D3 01 / D3 02`): the init pass did
  none of it, so the PC loaders after it resolved against the old party.
- Loc 1B2 (the tent) obj9 fn0 `20 0F / 19 0F / 1A nn ..`: the clone takes the LEAD's sprite (Crono reads the same by
  luck); `C9 E2 03` picks its arm by an item.
- fn0's `0B <self>` (245 static sites) never set $1000 bit 7, the byte C0/5AD1 and the queue build test.
- Ops 0x29/0x2A/0x2B/0x2C/0x2F/0x32 are the endings' staff roll. Their consumer is the main loop's C0/274D (via C0/00B4:
  bits 2/3 -> `TSB $46` + C0/75A0, bit 4 -> C0/278F/27EB, the caption line into $7E:D800 and its VRAM address $0BE5),
  which the port does not have: the VM side is ported here, the roll itself is not (no capture reaches an ending).
  PORTED 2026-10-08 (field_caption_plane.md): C0/274D's bits 2/3/4, the NMI's EB46-EB77 arms, the load's $1D7C-$1D86
  and FD/C124's BG3SC/TM bytes, BG3 drawn from the VRAM image; a capture of the roll is `--teleport 91` (scene 05B,
  fn0 `29 80`, no ending flag needed), check field-caption-plane-staff-roll-vs-rule-cartridge.

## 4. Side effects of the port

- `ct.exe --vm` (the static resolve, no ROM): the init pass now runs fn0's `CF` / `C9`, which jump when the character /
  item is absent -- five objects take their hidden arm (scenes 84, 85, 90, 223, 436). assets/script.py mirrors both
  ops, the rebuilt ct_assets.dat differs in exactly those five actor tables, and `vm-512-scene-actors` reads 1896.
- The shared bodies met a no-ROM run for the first time through the init pass: op 0x29's record walk over $FD:A000
  is bounded by the ROM length, and the party gate's C2/F958 / C2/8C95 table reads are skipped with no ROM.
- Op 0x24 no longer passes ct_vm.c's traced slot resolver (`field-party-slot-table` keeps 0x22/0xA9): it runs the
  same ctVmPartySlotTarget inside move.c and stores the object's $1600 byte.

## A kill across objects in the init pass (2026-10-25)

`runFunc()` runs op 0x0A on its target with no `mode[]` (the init pass), and the load took each object's `$1100,X` right
after that object's own fn0 -- so a LATER object's fn0 killing an EARLIER one (C0/6254 `STA $1100,X = 80`) was written
back over by the mirror loop at the pass's end. Loc 048 (the playthrough's 33_escape): the passed-out guard obj16's fn0
runs `0A 06` on its watcher obj3 when `$7F0198` bit 6 is set; the cartridge's obj3 stays at 80 (C0/5ACC skips it), the
port's came back as 07 and its range test called the guard's fn3 ("What are you up to?!") -- a fight the cartridge never
has. The mirror now carries the kill (ct_vm.c, `actors[n].dead`).

## The init walk steps over B1 (2026-10-27)

C0/58ED-5922 runs each object's fn0 in the load: `LDA $7F2001,X / BEQ ->5915`, `JSR ($5D6E,X)`, `BRA ->5900` -- the
handler's carry is never read, and only an op 00 byte ends the walk; then `INX / STA $1180,X` (5915-591B) leaves the
object's IP on the byte after that 00, the idle code the runner visits from the first frame. B1's handler is C0/353F
`TYX / INX / CLC`: inside the walk it is a one-byte step. (B2 = C0/3543 and B0 = C0/3002 for an NPC are `TYX / CLC`:
the walk would dispatch them forever, so no fn0 has one before its 00; AF = `JSR 3002 / INX`.)

`runFunc()` stopped on B1 as if it were a park and left the rest of fn0 to the runner, whose RETURN at priority 7
(C0/5F74 `CMP #07 / BEQ 5FB3`: `TYX / CLC`) parks on the 00 for good -- the code after it never ran. Loc 0DF's obj0 fn0
opens with a B1 and ends at its first 00, 24 bytes on (read it with `tools/romdis.py` from the location's script; the
bytes are not copied here); its idle code after that 00 tests `$7F0154` bit 1. After Johnny's race (the playthrough's
47_race) the cartridge's load writes `$1180` = 0208 (C0:591E, 45 frames into the load), the runner tests `$7F0154`
bit 1 (set by 10F's script), clears it (C0:6BCE) and takes control for Johnny's lines. The port's obj0 parked at the
00 and the scene never ran; with B1 a step the leg is SAME.

## The jump and compare family, and the census (2026-12-12, docs/ROADMAP.md F11)

`tools/vm_shared_census.py` counts, from the two sources, the opcodes whose arm in `CtFieldRunnerOne` is a call to a
`CtVm...` body that `ct_vm.c` calls too: before this change 110 of 217 shared and 107 private; after it 118 and 99
(`--list` names the private ones). Check `vm-shared-census-ratchet`: the private count only goes down.

Moved here: 0x10 / 0x11 (C0/62B5 / 62CB, the relative jumps), 0x12-0x16 (C0/62DE / 6313 / 6361 / 63A4 / 63E6, compare
and branch on locals and globals) and 0x18 (C0/6442, the storyline branch) are now `CtVmJumpCmpFamily` in `src/core/room/move.c`,
called by the graded runner and, through `vmSharedOp`, by step() and the init pass. The live VM's paraphrase
(`cmp_`, eight comparators picked by `mode & 7`, and no scratch bytes) is gone. What changes on the live side:

* the scratch the handlers leave: `$01D9`-`$01DC`, `$01C3`/`$01C4`, `$01DD` (op 0x16) -- as the ROM writes them;
* the comparator is the ROM's table C0/6467 (sixteen entries: 0-7 the 8-bit ones, 8-15 the 16-bit ones; 0x13 / 0x15
  enter at entry 8), not `mode & 7`;
* a mode past the table (>= 0x10, or >= 8 for 0x13 / 0x15) parks the object instead of comparing with `mode & 7`. No
  shipped script has one (sec. 2, "Checked and EQUAL").

`ct.exe --sweepops` after the move: 12660 / 12660 byte-exact, 0 mismatch, 0 lost.

## The party ops D9 / DA (2026-12-15, docs/ROADMAP.md F11; census 174 / 43)

0xD9 (C0/326C: the party scattered onto the walk programs C0/5CEC copied to $7F3720 / 3740 / 3760) and 0xDA (C0/345A: the
followers handed back to the regroup program $7F3700) are `CtVmPartyWalkFamily` in `src/core/room/move.c`, the graded runner's arms
as they were. The live VM keeps its scheduler in C (`CtSS`: the IP, the priority, the return slots), so it runs the body
through `vmPartyWalkOp` with three hooks:

* before the body, the three party slots' priority goes to $1C00,X (the completion test C0/329A-32B6 reads it);
* `claim`, as a slot's release starts: its priority and IP ($1180,X, which C0/32E3 pushes onto $7F0580,X) from `CtSS`;
* `release`, after it: `CtSS` takes the IP the body parked in $1180,X (16FF / 171F / 173F / 175F) and the pushed
  return slot, priority 0, the cadence shadow (`ctSetDc`) and the ticket stop (`vmTicketStop`), as before;
* `ringReset`, before the ring clear C0/327D / 347D: the follower bookkeeping (`ctRingNote`, g_daObj); the clear itself is
  the body's.

What changes on the live side: the ops write what the ROM writes and the live arms skipped -- the scratch $01C3 / $01C4,
$01C7 / $01C8, $01D9 / $01DA, $01DB / $01DD, the return slot in $7F0580 and DA's $1180 -- and the walk programs'
destination bytes come from the body's stores in WRAM (copied to the runner's private script image). The live arms'
port-only guards are gone (DA's `rgBase < 0`, D9's `d9Base < 0`: both are set whenever the scene has a body).

## The text and decision boxes BB / C1 / C2, C0 / C3 / C4 (2026-12-15, docs/ROADMAP.md F11; census 180 / 37)

0xBB / 0xC1 / 0xC2 (C0/3570 / 35B5 / 35FC: the text box) and 0xC0 / 0xC3 / 0xC4 (C0/3643 / 36AA / 36DD: the decision box)
are `CtVmTextFamily` in `src/core/room/move.c`, the graded runner's arms as they were (`ctVmTextRequest` and the decision arm),
now reading the operands through the script pointer and X from the caller. The live VM runs the body and mirrors the
host's box fields from what it did:

* the request arm (the only arm that parks with $0129 clear, which it sets): the string, the table at show time, the
  decision flag, the speaker and the option-line operand (`tbIndex`, `tbTableAtShow`, `tbChoice`, `tbObj`, `tbOpt`,
  `tbOp`, the slot's `tb`);
* the completion arm (carry set): the fields come down, and a decision's result ($7F0A80,X) goes to op 0x1A's C mirror.

What changes on the live side, all from the ROM:

* the decision request now writes $01D9 (3687 STA $D9, the whole operand byte), which the live arm skipped;
* the decision ops index their latch with X's high byte from $016E (3651 LDX $6D is 16-bit: 5A9C's STX $6D wrote the
  low byte only), as the graded runner did;
* $012D == 0 (no string table staged by B8) is the ROM's fatal hang C0/2E1E (3574 / 3647 BRL): the object parks for
  good, as the runner's trap does; the live arms ignored $012D.

## The object loaders 57-6D, 80-83 (2026-12-15, docs/ROADMAP.md F11; census 191 / 26)

The PC loaders 0x80 (C0/421E -> C0/426A) and 0x57 / 0x5C / 0x62 / 0x68 / 0x6A / 0x6C / 0x6D (C0/41E4..4214), the NPC
loaders 0x81 (C0/4476) and 0x82 (C0/4590 -> `CtObjLoad`) and the field enemy 0x83 (C0/46DF) are `CtVmLoaderFamily` in
`src/core/room/move.c`: the graded runner's arms, reading the operands through the script pointer. The live VM's own copies
(`npcLoadMirror`, `pcLoadMirror`, `loadMonMirror`, `loadGfxMirror`, the PC slot, lead and follower arms in
`src/core/room/ct_vm_objload.c`) are gone; `vmLoaderOp` runs the body in step() and in the init pass and mirrors the C fields from
the bytes it stored: the mode ($1100,X), the solidity ($1B01 bit 0), the collision gates ($1C80), the facing ($1600) and a
follower's position ($1800 / $1880). The lead's placement in the init pass stays the host's, as before.

Found on the way:

* **The sprite heap's cursor was at the wrong address.** C0/58D7 `LDX #8000 / STX $71` runs after 58AA `PLD` (D =
  $0100, the same as the queue heads' `STA $74..$77` the port already wrote at $0174-$0177), so the cursor is
  $7E:0171/0172; the graded loaders read it there (C0/456C `LDA $71`). The port's location load wrote $0071/$0072, and its
  live mirror read it there, self-consistently -- `src/core/room/ct_vm_wram.c` said so and left the move for later. With one body
  the cursor had to be the ROM's; `--scene 5`'s object rows are unchanged (`field-npc-loader-solid-byte`).
* **Op 0x83's big sprite** (record byte +4 = $23, 10 of 1471 sites): the graded arm trapped at 47E5's `JSR C0/E12A`; the
  live mirror already ran its port, `CtObjStageBig`. The body now runs it on both sides.
* Op 0x83's decompression adds its ROM cycles to the load's black window (`g_ctLzSpriteCycles`), as op 0x82's
  (`CtObjLoad`) and the old live mirror did.

## The PC controller AF / B0 (2026-12-15, docs/ROADMAP.md F11; census 193 / 24)

C0/3002 (0xB0) and C0/2FFD (0xAF: `JSR C0/3002 / INX / RTS`) are `CtVmPlayerCtlFamily` in `src/core/room/move.c`. 3002 returns at
once while `$0138` is set (the camera aligning for a tile copy); else 3009 `STY $C7` spills the op's own IP, and it
dispatches on `$1100,X`: 0 the lead (3040), 1 / 2 the followers (3030 -> C0/A26B, 3020 -> C0/A2CE), 3 and up nothing.
Each of the three arms stores `$1A01,X = 1` before its JSR; C0/A810's integrate consumes it (AB06 `DEC`).

* **The followers.** C0/A26B / A2CE (`CtVmFollowerStep`) measure their cursor (`$AC` / `$AD`) against the one in front
  (`$AB` / `$AC`), advance on a gap of `$18` while the lead moves and `$10` when he stands, and copy the entry's velocity
  and priority pair into their member's slot (`LDY $99` / `$9B`, 8-bit under C0/300B's `SEP #10`). Then the arm:
  9ED1 / 9F20 after an advance (`LDY $6D`), 9F6F on a hold. **9F6F does not reload Y**: a hold writes
  `$1681` / `$1601` and the tails' `$1680` through the member's slot, while the facing handlers of the `$9FF7` table
  reload `X = $6D` (`LDX $6D`) and the tails store `,Y` (C0/A171-A18B, A1E9's `CPY $97`). The port had the hold through
  `$6D` -- the same object in every visit a follower makes to its own B0, so nothing on screen changed; --sweepops found
  it on its first run over the two ops (`ctAnimDispatchXY`: x for the facing, y for the tails).
* **The live VM** ran the followers after the visit (`ctFolInline`, `ct_vm_follow.c`), gated on the first object of
  each mode with a position. They now run in the op, which is where the ROM runs them (B0 always ends the visit: both
  exits are `CLC`); `vmPcCtlFollower` mirrors the C fields and hands the velocity to the trail's integrate
  (`g_folInl`). `CtSceneUpdateFollowers` keeps the trail for a host that does not run the follower's visit
  (`--followtest`), on the same `CtVmFollowerStep`.
* **The lead's arm** (3040-3054: C0/9E29 with its head C0/9E84, then the touch probe C0/5B8D / C0/3154) is the hook
  `lead`: the graded runner runs the ROM's; the live VM keeps its own, because its host steps the lead (C0/881E,
  `CtPlayerControl`) before the pass and defers the step's commit (`g_leadDefer`, `g_leadAnimPend`).
* **The ticket.** The live VM kept the PCs' ticket in C (`g_leadTk`, `g_folInl`) and never wrote `$1A01`; the body
  writes it, and the live integrate counts it down for the PCs whose B0 ran (AB06), so the byte ends the frame at the
  cartridge's 0 (`vmdiff-wmask-party3`: f1 `$1A03 / $1A07 / $1A09` 01 vs 00 until then).
* The ring's and the party's bytes are named in `src/core/room/field_vm.h` (`FV_RING_*`, `FV_PARTY_*`, `FV_OBJ_*`), the first
  of phase P1 (docs/DECOUPLING_PLAN.md).

## The screen mode FF (2026-12-15, docs/ROADMAP.md F11; census 194 / 23)

C0/3FAF is `CtVmScreenModeFamily` in `src/core/room/move.c`. 3FB1 reads the sub and 3FB5 `STA $DF` stores it on every call, before
3FB7 `CMP #90` splits it; the live VM had never written `$01DF`. The >= $90 half is the 20-entry table C0/400E
(`4009 JSR ($400E,X) / 400C CLC`: every sub ends the visit):

| sub | handler | |
|---|---|---|
| 90 / 97 | C0/4036 / 4191 | `$013A / $013B / $013D` from the three operands, `$013C = 0`, `$0139 = 1` (the iris) / `4` (the colour circle); five bytes |
| 91 | C0/4055 | `$0139 = 2` (the iris closes) |
| 92 / 93 / 94 / 95 | C0/405D / 40EF / 40B3 / 4145 | the window wipe's handshake with C3/01E4 on `$0139` / `$0350` (the live VM's own copy, `ctWipeOp`, is gone) |
| 96 | C0/4181 | the vblank-flag spin and `JML FD/C000` (hook `reboot`) |
| 98-9C | C0/41B0-41C4 | `$0139 = 05 / 07 / 09 / 0B / 0E` |
| 9D | C0/41DC | `TRB $54` bit 1 |
| 9E | C0/41C8 | request entry 0C and park until it ends in 0D |
| 9F | C0/3E7C | `INY / INY / STY $C7 / LDA #08 / JSL C2:8004 / LDX $C7` |
| A0-A3 | $5F6E | the invalid-op stub; past A3 the index runs into code -- not ported (the graded runner traps, the live VM steps over) |

* **9F is the C2 gate's leaf 8**, C2/8D63 `LDA #FF / STA $30:7FE2 / RTS`: X at the JSL is 4008's `TAX` of
  `(9F - 90) * 2 = $1E` (C0/3E7C loads none), so `$04C9 = $1E`, `$04C0 = ip + 2`, `$04C1 = FF`, and the epilogue C2/834D
  runs as for every leaf. `$30:7FE2` is the cart's SRAM: the title screen's fourth-option flag that
  menu2_save_rest.md found cleared by C2/E8DA and by the blank-cart route 28053, whose SETTER was open
  (save_write.md sec. 4.1). This is it. The body hands the store to `hk->sram`; the live VM's goes to
  `g_ctSramSink` (field_state.c `fieldSramSink`: the byte and the battery file, as the cart keeps it at once), never on
  the look-ahead's copy. A linear walk of the 512 scene scripts from every function pointer finds no `FF 9F` (nor 93,
  94, 9A, 9D): the op is ported for the ROM's table, not for a script known to reach it.
* **The < $90 half and 96 leave the runner** (3FD6 `LDX #06FF / TXS`, then a JML): hooks `leave` (the fade loop's first
  `DEC $19`, then the sequence or the bank-$FD warp request) and `reboot`, both parked on the op. With no hook (the
  graded runner, the sweep) they trap.
* --sweepops now seeds 9F too (`FF:60` over fifteen subs); its deepest SP falls to `$01E7` (the JSR + JSL), which the
  "not compared" line measures.

## The scheduler 00 / 02-07 (2026-12-15, docs/ROADMAP.md F11; census 201 / 16)

The return C0/5F74 (00) and the call family C0/5FB6 (02), 607E (03), 6109 (04), with their party-slot forms C0/61E9 /
61FE / 6214 (05-07), are `CtVmSchedFamily` in `src/core/room/move.c`, on the ROM's bytes: the IP $1180,X, the level $1C00,X, the
saved IPs $7F0580 (a $80-byte row per level), the busy byte $1C01,X and the caller's latch $7F0980,X.

* **The live VM keeps its scheduler in C** (`CtSS`: `addr`, `prio`, `ret[]`), because the touch invokes, the
  pre-empts, the menu's and the battle's returns and the queue build all read it. `vmSchedOp` publishes the objects
  an op touches (itself for 00, the target for 02-07) into $1C00 / the $7F0580 row / $1180 before the body and reads
  them back after; an install arm (the target's level changed) also takes the target's IP and drops its mover
  (`vmTicketStop`, the C side of 6031 / 60FA / 6196's STZs).
* **The wait is the ROM's.** A 04/07 parks on its own byte (61A4 `TYX / CLC`) with $7F0980,X armed and polls through
  61A7 on every visit; the port's own model (the IP past the call, `waitObj` / `callAddr`, the pre-dispatch poll
  `ssCallBusy`, the seed's reconstruction in ct_vm_bridge.c) is gone. call_wait_latch_preempt.md.
* **Idle.** The ROM has no idle state: a function ends on a 00 at level 7, which parks (5F7B BEQ ->5FB3). The port
  holds such an object as `addr < 0`; its $1180 now keeps that 00 (the visit's write-back skips an idle object), so a
  call on it saves the 00 at level 7 as the ROM does. A function the port's C paths started on an idle object saved
  no IP (they push only `addr >= 0`); its 00 then publishes itself as level 7's slot -- the scan lands on a 00 at
  level 7, which parks the same way.
* The body writes the whole staging the old copy skipped ($D9 / $DB / $DD / $DF; reqScratch wrote only $E1 / $E3):
  `vmdiff-wmask-party3` now meets obj32's pre-existing divergence at f122 ($01DF) as well as f125 ($01E1).


**Saved states (CTFS v5, 2026-12-17).** The old runner kept a waiting 04/07 in `CtSS.waitObj` (>= 0 exactly while the
ROM's latch `$7F0980,X` would be set, a pre-empted waiter included) and parked the IP just past the op (`callAddr + 3`);
it never wrote the latch. A snapshot of that runner, loaded into this one, left the waiter past its op with the latch
clear: it went on as if the call had returned. Measured on `field-defeat-holds-the-room-and-the-fight-sprites-vs-rule-cartridge`
with `yakra_defeat_039.state` made by main's port (0a4f42cc): the field held 40 frames at f221 and the defeat never
reached C0/02A0 -- the check failed; the same state through the translation passes, and so does one this build made.
`CT_STATE_VERSION` is 5: `CtSceneLoadState` moves a v3/v4 waiter onto its op (`addr = callAddr`) and sets the latch
(`FV_CALL_LATCH`, 1 where `waitObj >= 0`, else 0), and `tools/fixtures.py` remakes a `ctfs` fixture whose header names
another version, as it does one of another size (`Belthasar --statesize` prints both).

## The movers 8F / 92 / 94-9A / 9C-A1 / B5 / B6 (2026-12-22, docs/ROADMAP.md F11; census 218 / 0)

The last sixteen private arms, and 9A, which only the live VM had. The body is `CtVmMoverFamily` in `src/core/room/move.c`: a heading
of the script's own (92 C0/4E73, 9C 4EC7, 9D 4F0A), toward an object or a party slot until adjacent (94 5215, 95 5410, 9E
52C0, 9F 54F5, 98 534A, 99 550E, 8F 5429, and the perpetual B5 3546 / B6 354F around 94 / 95), toward a tile (96 4F61, 97
5084, 9A 4FEA, A0 5129, A1 5191). `src/core/room/ct_vm_mover.c` keeps the C side alone (`moveOp`).

* **It waited on one truth per byte** (docs/DECOUPLING_PLAN.md P2): the live mover ran on C copies of the speed `$1A00,X`, the
  ticket `$1A01,X`, the step's velocity `$1900,X` / `$1980,X`, the latch `$7F0B00,X`, the collision byte `$1C80,X` and the snap
  byte `$1C81,X`. The copies are gone; what the body stores is what C0/A810 integrates.
* **`$1A80,X`, the leg in progress** (92 / 98 / 99 / 9A / 9C / 9D: `INC` at the issue, `STZ` at the leg's end) was never
  stored by the movers: the port asked its walk mark `hasTask`. (7A's jump stored it, C0/4E1B, and asked `hasTask` too.) The
  mark stays, for the picture alone. A state saved before (CTFS v3-v5) gets the byte from the mark, and 0 off a leg op.
* **The walls are the image's plane.** C0/ACFD reads `$7E7000` / `$7E7040` under `$1D1E`; the port asked a host hook
  (`CtSceneSetTileSolid`) that read the collision module's own copy, and an image without the hook had no walls. The hook,
  its two implementations, the switch `CT_NOCATWALL` and the harness's copy of the plane are gone.
* **One port of each routine.** The live VM had its own C0/ABA2 (`mvAngle`), C0/ACFD, C0/305D and C0/5B95 (`CtVmSolid...`),
  with the ROM's tables read from an asset. It now runs `CtMoveDirAngle` (--sweepaba2), `CtBuildVelocityPriority`
  (--sweepacfd), `ctArriveSnap305D` (--sweepsnap) and `CtCollisionActorMovable` (--sweepsolid's three phases, --sweepactor).
* **B6 passes the inner carry through.** 354F has no `CLC` before its `RTS` (3546's B5 has): with the target adjacent, C0/5410
  returns SEC with the IP put back, and C0/5A93 dispatches the op again until the visit's budget is spent. The port ended the
  visit. The repeat finds the same tiles and writes the same bytes.
* **The scratch is written.** `$C7`, `$D9-$E5`, `$E9`, `$EE-$F7` now hold what the ROM leaves. It showed one more writer: the
  drain stores the frame it is about to stage in `$EE` before it asks for the arena slots (CC0B, CF2B, D297, D553, D615 `STA
  $EE`), so on the cartridge `$01EE` is the last heading only until the next frame change. The drain stores it now.

* **Op 7A's distance takes its sign from the borrow** (4D55 / 4DA8 `BCS`), not from bit 7 of the difference: a target 128
  tiles or more ahead divides the difference as it is. The port asked bit 7. The grid holds a borrow with bit 7 clear and no
  borrow with bit 7 set on each axis, so bit 7, "always negate" and "never" each fail it on X and on Y.

MEASURED (216 and 12960 since op D6 joined, 2026-12-23): --sweepops 215 opcodes, 12900 / 12900 (9A and A0 joined the grid: 60 cases each over the ticket, `$1A80`, the
snap bit and the arrival; C0/ACFD's wall arm is --sweepacfd's, the grid never sets `$1C80` bit 0). The attract (scene 433,
9000 frames, tools/port_ab.py against the build before): 4546 pictures, 0 differ. Both bodies side by side over the same
demo, 10,009 mover visits: every per-object byte but `$1A80` the same. The cartridge's own calls (`shadow-attract`): C0/5129
(A0) 92 of 92, C0/ACFD 3150 of 3150, and `$01EE` out of the drain's dead scratch in the three shadow checks.

The write mask: the step's staging is in the image now, so its bytes are claimed. `$DE-$E0` and `$E5` are excluded in
`--vmdiff` as `$D9` is: the draw (C0/B2A3, B292, B7C5, B90A) rewrites them after the VM in every frame. `$EE` is excluded only
with the frame legs off: the drain rewrites it when an object's frame changes (CC04-CC07 skip CC0B otherwise), and with no
drain nothing here does. With them on it is compared, and `vmdiff-framelegs-party3` differs first at f2: the cartridge's 0B is
the frame of the lead (`$0F03`), who walks under the held pad there and stands here, where no player layer runs; the movers'
own headings agree at f6, f8 and f10. `vmdiff-wmask-party3` has no divergence left (2 before) on a wider mask: `$01E1` agrees
now, `$01DF` left with the exclusion. Manoria's nuns and Frog lose their `$01E1` residual (19 -> 18 and 4 -> 3 addresses).

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/core/room/ct_vm.c`; the code keeps the ROM reference and points here.

* **vmSharedOp, the shared bodies' dispatch** (`src/core/room/ct_vm.c`, above `static int vmSharedOp(Mem* m, const uint8_t* B, int hdr, int addr, int obj, CtHR`):

  ```
  The shared bodies with no C mirror, one dispatch for both runners of this file (step() and the init pass runFunc).
  Each is move.c's body (CtFieldRunnerOne calls the same function; --sweepops checks it against the ROM). The init
  runner C0/58ED dispatches through the same table C0/5D6E as the event runner and ignores the carry, so runFunc
  takes the same bodies (disasm/notes/live_vm_op_gaps.md). `B` is the body, `hdr` its header length (the ROM's IP
  is body offset + header). Returns 1 if the op was one of them (*h = IP, carry).
  ```
