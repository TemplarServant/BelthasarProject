# The $C2 party / roster / heal family, and the third slice of the delegation

Seven of the ten opcodes that reach `JSL $C2:8004` had **no arm at all** in the runner that executes
the game. Recruiting did nothing, "is this character with us?" always answered yes, and an inn left
the party wounded — while `--sweepops` reported all ten byte-exact, because it grades the *other*
runner.

Third slice of the same program as `field_item_gold_family.md` (the `$C1` item family) and
`field_party_slot_table.md` (the `$0197` table). Same shape, bigger payload.

---

## 1. THE FAMILY

Ten opcodes, all with the same prologue and a `JSL $C2:8004` carrying a leaf index:

| op | ROM | what it does | live-VM arm before this |
|---|---|---|---|
| 0xCF | C0/388D | has-character (branch) | **none** |
| 0xD0 | C0/38BE | add to the RESERVE roster | **none** |
| 0xD1 | C0/38D3 | remove from it | **none** |
| 0xD7 | C0/37F9 | count an item into a local | **none** |
| 0xF8 | C0/3E5C | heal the party (both leaves) | **none** |
| 0xF9 | C0/3E6E | recompute max HP (leaf 6) | **none** |
| 0xFA | C0/3E75 | refill MP (leaf 7) | **none** |
| 0xD2 | C0/38E8 | party membership (branch) | own arm |
| 0xD3 | C0/3919 | join the active party | own arm |
| 0xD4 | C0/394E | leave it | own arm |

Site counts, from `tools/ophist.py`'s fn-pointer walk over the 504 shipped scenes (deduped by body
offset, so shared code counts once): **0xCF 44, 0xD0 66, 0xD1 4, 0xD7 12, 0xF8 25, 0xF9 1, 0xFA 1 =
153 sites the live VM used to step over.**

### Two traps this family carries, both already written down in move.c's arms

* **The carry is NOT uniform.** 0xD0/0xD1/0xD3 END the visit (carry 0 — their handlers contain no
  `SEC`/`CLC` anywhere, and the entry carry is 0 because the runner's dispatch does a SIXTEEN-bit
  `ASL` at C0/5AAD, so an opcode ≥ $80 does not set it). 0xD4's carry is the last `CMP $D9` that
  ran. The rest set it. That is why the shared body returns the carry instead of letting the caller
  assume one — the `$C1` item family could assume, this one cannot.
* **The branch polarity is the OPPOSITE of the `$C1` side's.** 0xCF and 0xD2 take the jump when the
  leaf returns **NONZERO** (the character is ABSENT), where 0xC9/0xCC take theirs on zero.

---

## 2. WHAT WAS DONE — the same delegation, mechanically

`move.c` already had all four case bodies, byte-derived with citations and graded. They were **moved
verbatim** into `CtVmPartyGateFamily(ram, rom, romLen, script, ip, CtHRet* out)`; the only edit was
the result protocol (`h.x = …; break` → `out->x = …; return 1`), applied by script and asserted (no
`h.ip`/`h.carry`/`h.ok`/`break` may survive in the moved text). `CtFieldRunnerOne`'s switch now
calls it, so **that call is what `--sweepops` micro-executes** and the shared body keeps its grade:

```
sweepops: 210 field-script opcodes ... 12600/12600 byte-exact ... (0 mismatch, 0 lost)
   ... CF:60 D0:60 D1:60 D2:60 D3:60 D4:60 D7:60 F8:60 F9:60 FA:60
```

600 micro-executed cases across the family, unchanged by the refactor.

`ct_vm.c`'s `step()` then gained a four-line arm for the seven opcodes that had none. The ROM image
comes from the live VM's existing `gRomImg`/`gRomImgLen` (`CtSceneSetRomImage`, set by both
`Belthasar` and `ct.exe`); a NULL image is not special-cased here because every ROM read inside the
gate is already bounds-checked against `romLen` in move.c.

**0xD2/0xD3/0xD4 were deliberately NOT migrated.** They have real arms in `ct_vm.c`, hand-derived
down to the carry analysis, and several pinned fair/join checks stand on them. Moving those is its
own change with its own validation, not a rider on this one.

---

## 3. HOW IT IS GRADED — and the census that decided the fixture

`field-party-gate-live-vm`: scene 71 obj19 slot1 reaches a bare `F8`, so activating it must take
`CT_ITEMDEMO`'s wounded party to full.

```
control  party: 000180 res=808080808080 0:20/70,8/8 1:25/65,12/12  partyops=0
activate party: 000180 res=808080808080 0:70/70,8/8 1:65/65,12/12  partyops=1
```

Mutation: replacing the delegation with the old "advance the IP and do nothing" turns it red.

**Why scene 71 and not Crono's bed.** The bed is the obvious fixture and it does not work: scene 2
obj11 slot1 is `C0 0E 06 / 1A 01 1E / EA 2B / F8 / …`, and the run parks forever on the op-0xC0
DECISION BOX two instructions before the heal — traced, `[run obj11] @0571 op=C0 p1` repeating to
the end of the run. Neither `TB_AUTOADV=1` nor a `--play` A-press sequence gets past it. So a census
was run for family ops with **no box (0xBB/0xC0-0xC4/0xC8) in front of them** on the path from an fn
entry: **244 (scene, object, slot) entries** qualify, and scene 71 obj19 is the cleanest heal among
them. Everything else is behind dialogue.

That census is also the honest reason this check grades ONE opcode of the seven: the rest are
reachable only through a textbox no headless driver can dismiss.

---

## 3b. ⚠ A DEFECT THIS DELEGATION SHIPPED WITH, AND WHY NOTHING CAUGHT IT

The first version of the extraction moved move.c's case bodies **verbatim**, and the mechanical
transform only rewrote the result protocol. It left five operand reads pointing at move.c's own
source:

```c
int arg  = r[0x12001 + ((ip + 1) & 0xFFFF)];   // the ROM's $7F:2001
int slot = r[0x12001 + spill];
int disp = r[0x12001 + spill];
```

Correct for `CtFieldRunnerOne`, which passes `script = r + 0x12001` so the two are the same pointer.
**Wrong for `ct_vm.c`**, whose script is host memory and whose `addr` is body-relative — the read
lands `header` bytes away (scene 2's header is 0x280, scene 21's 0x460) in a region a live
`Belthasar` run never fills. `CtVmItemFamily`, written by hand rather than extracted, does not have
this defect: it reads `script[…]` throughout.

**Neither existing grade could see it.**

* `--sweepops` is structurally blind: it micro-executes only the caller for whom the two pointers
  coincide. 12600/12600 held with the defect in place — the blindness class in
  `ct-sweepops-blindness-classes`.
* `field-party-gate-live-vm` could not see it either, and for a reason worth stating: the only arms
  a headless drive can reach without a textbox are `0xF8/0xF9/0xFA`, and **those read no operand at
  all**. The check was right about what it covered; the broken part was outside it.

It was the adversarial review of the derivation that found it, not a test.

The body now reads `script[…]` throughout (a no-op for move.c: `--sweepops` stays 12600/12600), and
`field-party-gate-operand-source` pins the thing that distinguishes them. Scene 41 obj10 slot3 is
`CF 02 05` at body `0344` — operand 02 = Lucca, displacement 05 — and since 0xCF branches when the
leaf returns NONZERO (absent), the target is `spill + disp = 0346 + 05 = 034B`:

```
fixed:  gateop: op=CF arg=02 ip 0344->034B carry=1
broken: gateop: op=CF arg=02 ip 0344->0347 carry=1      (the fall-through)
```

The **IP** is the discriminator, not the printed operand.

## 4. OPEN

* **0xD2/0xD3/0xD4 still run their own arms** in `ct_vm.c` rather than the shared body. They were
  derived carefully (including the carry) but they scan `$7E:2980` directly instead of going through
  the gate, so anything the gate does *besides* the scan is skipped for them. What that "besides" is
  — the `C2/834D` epilogue is the candidate — is NOT established here.
* **0xCF/0xD0/0xD1/0xD7 are wired but not behaviourally graded.** `partyops` proves the arm is
  reached in scene 41 (obj10/obj11 fn3 both report `partyops=1`), but no fixture discriminates their
  results, for the box reason above. A trace pin like `CT_SLOTTRACE`'s would close 0xCF's branch
  polarity specifically.
* The reserve roster `$7E:2983-88` is now printed by `CT_BAGDUMP` and stays `808080808080` in every
  fixture — nothing in the repo recruits.

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/core/room/move.c`, verbatim; the code keeps the ROM reference and points here.

* `src/core/room/move.c`, above `// C2/8CBE -- the reserve insert loop, shared by leaves 1 and 2. Pushes 'a' into slot 3 and walks th`:

  ```
  ---- The $C2 party gate, C2/8C36 ($C2:8004 = BRA -> JSR C2/8C36) ----
  Used by 0xD2 (489 sites), 0xD3 (127), 0xD4 (127), 0xD0 (66), 0xCF (44), 0xF8 (25), 0xD7 (12), 0xD1 (4), and
  0xF9/0xFA (1 each), 0xD5 (leaf 10, equip: the Blackbird's confiscation). No hardware or waits; the only long accesses
  are three ROM table reads and two MVN blocks.
  The prologue sets DB = $7E and DP = $0400 ($C0 = $7E:04C0); SEP #30 makes A/X/Y 8-bit, so STY $C0 / STX $C9
  truncate.
  PHP (8C38) / PLP (8C57) bracket the call, so no leaf's carry reaches the caller: each op exits with its entry
  carry, which is 0 (5AAD ASL A is 16-bit on a value below $100). Ops 0xD0/0xD1/0xD3/0xF8/0xF9/0xFA therefore
  end the visit; 0xCF/0xD2/0xD7 set carry after the call, and 0xD4's carry is its last CMP $D9.
  The gate does not preserve X: C2/82E1 always ends at X = $2830 and C2/834D's PLP narrows it to $30, which op
  0xF8's second STX $C9 shows.
  ```

* `src/core/room/move.c`, above `static int ctVmC2Leaf10(uint8_t* r, const uint8_t* rom, int romLen) {`:

  ```
  C2/8D8F (leaf 10, op 0xD5 `D5 pc item`): equip. Item 0 puts the PC's four slots back to the empty ids, C2:8DDF
  00/5A/7B/94 into the record's +29/+28/+27/+2A (C2:894F), Ayla's record ($2790) keeping her weapon (8DB3 CMP #2790
  -> INC $CC); any other item goes to the slot C2/8881 finds for it (the bounds C2:88A8 5A/7B/94/BC: weapon, armor,
  helmet, accessory; past BC nothing), the slot's old item into the bag (C2/8791) and the new one out of it (C2/87D5).
  Both arms end in C2/8D1C (max HP) with REP #30 left on, so the gate's STA $C1 is 16-bit: `wide`.
  ```

* **Op D5 with no dump** (MEASURED 2026-12-24, `tools/leg_window_cmp.py`, windows `op-d5-*-no-dump`, port with CT_NO_ROM=1
  against the cartridge). Two scripts hold the op: 0A3 @006E `D5 04 3D` (Frog, the Masamune) and 173 @0612-062A `D5 01..05 00`
  (the Blackbird; each behind a `D2`, so only for who is in the party). C2:894F and C2:8DDF were read from the ROM image and
  `ct_assets.dat` holds neither, so from 0.25.0 to 0.37.0 a player's port read 0 for both:
  - 0A3: the Masamune went to the sheet's byte +0, the character's number (04 -> 3D), and the number to the bag as an item 04.
    The old sword stayed in Frog's hand and the Masamune was nowhere. The menu picks the attack formula by the number's low three
    bits (C2/91DB): Ayla's, 41 where the cartridge has 69. Loc 049 (Cyrus's grave, @010E `BD 48 69 27 7E 0E C7 0E CB 3D 4A 69 27
    7E 42`) writes the true Masamune into the sheet whatever it holds.
  - 173: nobody lost their equipment, and the number of each one present became 00. The menu then counts their attack as
    Crono's (Ayla 90 for 151 on leg 131's sheets), and C1/FABE no longer raises Ayla's fists with her level.
  - Nothing writes a sheet's number back, and the sheets are in the save (`save_write.md`): a save made after keeps it.
  Both tables are in `src/core/room/move.c` now.

* `src/core/room/move.c`, above `int CtVmPartyGateFamily(uint8_t* r, const uint8_t* rom, int romLen,`:

  ```
  ---- The $C2 party / roster / inventory-count family: C0/388D (0xCF), 38BE (0xD0), 38D3 (0xD1), 38E8 (0xD2),
  37F9 (0xD7), 3919 (0xD3), 394E (0xD4), 3A68 (0xD5), 3E5C/3E6E/3E75 (0xF8/0xF9/0xFA) ----
  Ten ops over 896 static sites, all reaching JSL $C2:8004 with a leaf index. Shared with the live VM (ct_vm.c),
  see disasm/notes/vm_two_implementations.md.
  The carry varies: 0xD0/0xD1/0xD3 end the visit (no SEC/CLC, entry carry 0), 0xD4's is its last CMP $D9, the rest
  set it; so it comes back in `out`. The branch polarity is the opposite of the $C1 side's: 0xCF/0xD2 jump when the
  leaf returns non-zero (PC absent). `script` + `ip` as in CtVmItemFamily. Returns 1 if `script[ip]` is in it.
  ```

* `src/core/room/move.c`, above `int arg = script[(ip + 1) & 0xFFFF];                   // 38EC / 37FD`:

  ```
  The simple half: C0/388D (0xCF), 38BE (0xD0), 38D3 (0xD1), 38E8 (0xD2), 37F9 (0xD7). One prologue:
    TYX / INX / TDC / XBA / LDA $7F2001,X / INX / STX $C7 / <stage> / LDA #leaf / JSL $C2:8004
  so the operand is at ip+1 and $01C7 (16-bit) gets ip+2. The staging decides what the gate's STY $C0 /
  STX $C9 record: 0xCF/0xD0/0xD1/0xD2 TAY (Y = operand, X = ip+2); 0xD7 TAX (X = the item id, which leaf 12
  reads from $04C9, and Y = the runner's raw IP into $04C0).
  ```

* `src/core/room/move.c`, above `int arg = script[(ip + 1) & 0xFFFF];`:

  ```
  C0/394E: leave. The only member that works before the gate: it scans the party object slots
  $0197/$0199/$019B and compares each one's $1101,X (char id) with the operand.
  The scan stops at the first empty slot, and 3998 BMI ->39B1 jumps into the compaction, so an empty
  slot 1 still shifts $019B up and runs the palette shift without comparing slot 2.
  The carry is the last CMP $D9 that ran (or the entry 0): the gate's PHP/PLP keeps it and 39DE LDX $C7 /
  RTS follows. The found path therefore continues (CMP sets carry on equality).
  ```

Detail that stood as comments in `src/core/room/ct_vm.c`; the code keeps the ROM reference and points here.

* **The $C2 party / roster family in the VM** (`src/core/room/ct_vm.c`, above `CtHRet pg; pg.ip = addr + sc->header; pg.carry = 1; pg.ok = 0;     // the ROM's `):

  ```
  ---- The $C2 party / roster family: C0/388D (0xCF has-character; jumps when the leaf returns nonzero),
  C0/38BE (0xD0 add to the reserve roster), C0/38D3 (0xD1 remove from it), C0/3919 (0xD3 join), C0/394E (0xD4
  leave), C0/3A68 (0xD5 equip, leaf 10), C0/37F9 (0xD7 count an item into a local), C0/3E5C/3E6E/3E75 (0xF8/0xF9/0xFA heal the party); move.c's
  CtVmPartyGateFamily. With no ROM image every ROM read inside the gate is bounds-checked, so it takes the
  routine's own zero-fill arm.
  0xD3 is leaf 1 (C2/8C79) whole: `JSR C2/8CF7` first (the joiner's reserve entry marked empty, `| 80`), eviction
  into the reserve when the three slots are full (8C88-8CCC), and C0/392F-3949 ($78, the object into $0199/$019B).
  0xD4 compares `$1101,X` for X = $0197/$0199/$019B (the objects, not the roster $2980), and the carry that
  decides the visit is the last `CMP $D9` that ran; with every slot empty (`3998 BMI ->39B1`) it stays the entry
  0 and each D4 ends its visit.
  0xD2 is not routed here: it has its own arm below.
  ```

* **The C mirror of $1100,X follows the family (leg 104)** (`src/core/room/ct_vm.c`, above `for (int n = 0; n < sc->nobj && n < 64; n++)`):

  ```
  ...and the C mirror of `$1100,X` follows every move mode the family wrote: 0xD4 / 0xD6's leaver (C0/39CA and C0/3A07s arm,
  `LDA #03 / STA $1100,X`) is no longer a follower to the conga (CtSceneUpdateFollowers picks members by `$1100,X`, `vmMode`; the C mirror `sc->mode` is gone since 2026-12-23),
  as C0/3002 sees it (`300F LDA $1100,X`: 3 and up return). MEASURED on the rule's cartridge, playthrough leg 104
  (the dactyls' flight, loc 12D): object 6 leaves the party on f89037 (`$110C` 01 -> 03) and keeps the static
  pose `AC 6A` gives it (`$168C` = FF); the port ran the follower's hold arm on it (C0/9F6F -> A1E9 -> A211: 00), its
  animation timer a frame behind from f89263 -- the carried dactyl's wings another frame (1411 px on f91200).
  ```
