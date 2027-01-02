# BATTLE SPRITE Z-ORDER — the OAM list is a per-frame DESCENDING SORT BY SCREEN Y

User report (translated from Portuguese): *"the Z priority of the sprites in the battle's attacks is not canonical (when
sprites overlap)"* — when two battle sprites overlap (most visibly while a PC is attacking, i.e. while
it is standing on top of its target), the wrong one wins.

Companion to `battle_animeng_builder.md` (PART 3: `$967B` → assembly → `$9F47` → the CF/EAC5 compose that
writes `$7E0700`). That dossier derived what a combatant's cells look like and where they go; it left
**which OAM slots a combatant gets** (`$C9`, "the OAM cursor") unexplained. This closes it.

---

## HEADLINE

**Every frame the battle engine BUILDS a list of its render objects and SELECTION-SORTS it, descending, by
the object's live screen Y (`$1D17,obj` = `$1D23+cmb`). The sorted list is then walked in order, handing out
OAM blocks from entry 4 upward. Lower OAM index = in front on SNES, so the combatant with the LARGEST screen
Y is the FRONTMOST — a plain depth sort, with PCs and enemies fully INTERLEAVED.** There is no
"PCs draw over enemies" rule anywhere in the ROM; the port had one, and that is the report.

---

## 1. The ROM (bank CF; `tools/romdis.py 0x0FE830 0x60` and `0x0FE880 0x50`; DP = `$1D00`)

```
FE83F  LDY #000C                       ; render objects 0x0C .. 0x16  (obj = cmb + 0x0C, combatants 0..10)
FE842  LDX #0000                       ; X = list cursor
FE845  LDA $96E9,Y / BEQ ->FE86A       ; PRESENT? ($96E9+0x0C = $96F5[cmb] -- the same present array the
                                       ;   enemy-name builder reads as $96F8 = $96F5[3+slot])
FE84A  LDA $1D17,Y / STA $8A,X         ; ** THE SORT KEY = $1D17,obj = $1D23+cmb = the combatant's LIVE
                                       ;    SCREEN Y ** -- the very byte CF/EAF2 uses as the compose baseY
FE84F  TYA / ORA #40 / STA $A1,X       ; id[X] = obj | 0x40   (bit6 = the body entry)
FE854  INX
FE855  LDA $A5C1,Y / STA $1D39,Y       ; a SECOND entry for this object when $A5C1 != 0:
FE85B  BEQ ->FE86A
FE85D  LDA #01 / STA $1D39,Y
FE862  LDA #FE / STA $8A,X             ;   key = 0xFE -> always sorts FIRST = always frontmost
FE866  TYA / STA $A1,X                 ;   id (bit6 CLEAR)
FE869  INX
FE86A  INY / CPY #0017 / BNE ->FE845   ; 11 objects
FE870  DEX / STX $30                   ; $30 = count-1
FE873  LDY #0000
FE87A  .outer: TYX
FE87B  .inner: LDA $1D8A,Y / CMP $8B,X / BCS ->FE897   ; key[Y] >= key[X+1] ? keep
FE882          <swap key[Y] <-> key[X+1]>  <swap id[Y] <-> id[X+1]>     ; else swap
FE897  INX / CPX $30 / BNE .inner
FE89C  INY / CPY $30 / BNE .outer      ; ** SELECTION SORT: position Y ends up holding the MAXIMUM of the
                                       ;    remainder -> the list is DESCENDING in Y **
FE8A1  LDA #FF / STA $1DA2,Y           ; terminator
FE8A6  LDY #0000 / STY $C5 / STY $C7 / STY $C3
FE8AF  LDY #0010 / STY $C9             ; ** the OAM cursor starts at ENTRY 4 ** (entries 0-3 are the
                                       ;   bracket / target hand -- which is why those are always in front)
FE8B4  loop: LDX $C3 / LDA $A1,X / ... ; walk the sorted list; each entry composes its cells at $C9 and the
                                       ;   compose advances $C9 by 0x10 per 4-sprite block (CF/EABD, EB7F)
```

Ties: the compare is `key[Y] >= key[X+1] -> keep`, so **equal keys preserve the build order** — the LOWER
object index stays in front.

## 2. Oracle proof (four fights, exact)

`--peek <state> OUT [--btnscript ...]` writes `OUT.oam` + `OUT.wram`; `tools/ct.py oam` decodes the blocks
and `$1D23+cmb` comes from the same capture's WRAM. Each combatant's tile base is fixed for the fight
(`battle_animeng_builder.md` §4: Crono 0x08-0x0E, Marle 0x20-0x26, seat2 0x28-0x2E, enemies 0x40+), so the
blocks identify themselves.

| fight | `$1D23` of the present objects | expected (desc Y) | OAM blocks 4-7, 8-11, 12-15, … |
|---|---|---|---|
| forest f100 | Crono 71, Marle 144, cmb3 67, cmb4 95, cmb5 127 | 1, 5, 4, 0, 3 | Marle, 060, 048, Crono, 040 = **1,5,4,0,3** ✓ |
| forest, Crono mid-attack (`100:4,0:8,100:4,0:60`) | Crono 71, Marle 144, cmb3 **63**, cmb4 95, cmb5 127 | 1, 5, 4, 0, 3 | Marle, 060, 048, **Crono, 040** ✓ — the attacker draws IN FRONT of the enemy it is standing on |
| GATO (`gato_charm2`) | Crono 147, Marle 111, GATO (cmb6) 118 | 0, 6, 1 | Crono, GATO (12 cells), Marle ✓ — **GATO draws in FRONT of Marle** |
| bat9 3-PC (`bat9_lake`) | 0:128, 1:124, 2:128, 6:134, 7:127, 8:143 | 8, 6, 0, 2, 7, 1 | 088, 068, Crono, seat2 (pal7), 080, seat1 (pal6) ✓ — including the **0-before-2 TIE** |

## 3. What the port did, and the fix

`src/app/field.c` composed a FIXED layer stack: `GATO → notes → Hetake → generic enemies → dissolve → [FG punch]
→ PC stance → entrance → Crono idle → Crono swing → Marle swing → victory pose`. So every PC beat every
enemy in an overlap — and GATO's own fight, where the oracle puts him in FRONT of Marle, was wrong the other
way round.

Shipped:

- **`battleObjOrder()`** — the §1 build + selection sort, key `h->mvLiveY[cmb]` (our port of `$1D23+cmb`;
  `mem[0x1D23+cmb]` when the mover has not staged yet, e.g. the `CT_BATTLE_RENDERWRAM` vehicle).
- **`battleCombatantsRender()`** — ONE walk over that list, back-to-front (our compositor paints later on
  top, the SNES puts the lowest OAM index on top), offering every per-combatant layer each combatant in
  turn; each layer filters itself on `BATTLE_ZSKIP(cmb)`. The per-combatant call ORDER inside one iteration
  is unchanged (stance → entrance → idle → swing → victory pose) because those are LAYERS OF ONE combatant,
  not separate objects.
- The interactive compose, the headless `CT_BATTLESHOT_AT` hook and the `CT_BATTLE_RENDERWRAM` vehicle all
  call it, so the three agree — renderwram used to draw no GATO / Hetake / dissolve at all (bat3's pinned
  frame had NO enemies in it).
- `CT_BATTLE_ZTRACE=1` prints the list whenever it changes: `zorder f400: 8(143) 6(134) 0(128) 2(128) …`.

The **FOLIAGE (FG) punch** moved from "after the enemies, before the PCs" to after the whole combatant pass:
with the two interleaved there is no longer a moment "after the enemies", and the hardware treats them alike
anyway — PC and enemy cells carry the SAME OBJ priority in every capture (forest all prio 2: Crono attr
0x2A, Marle 0x2C, Hetake 0x22; GATO and bat9 all prio 3: 0x3A / 0x3C / 0x32). The prio-3 bracket/hand still
draws after the punch, as it must.

## 4. OPEN

- **`$A5C1` — the always-front second entry.** Set for **bat2's Avian Chaos** (`$A5C1[obj 0x14] = 0x80`, a
  FLYING enemy) and zero for every walker in every other capture; its extra entry's key is `#FE`, so the
  object is hoisted to the front, and bat2's OAM indeed starts with the Avian's block although its Y (111)
  would place it fourth. **Not modelled**: nothing in the ROM statically writes `$A5C1` (`tools/ct.py refs
  0xA5C1` finds no store; the boot only CLEARS it, writer CF:FB9A), so where the flag comes from — and what
  the two entries emit differently (bit6 of the id byte) — is underived. Our list puts such an object at its
  Y position: right for every non-flying formation, one slot too far back for a flyer.
- **The bit6 id flag** (`obj | 0x40` on the body entry) is carried into the emit loop at FE8B4-FE8CF and not
  decoded here.
- **`$96F5` presence** is the ROM's list gate; the port does not model that array, so `battleObjOrder` sorts
  all 11 and lets each renderer decide whether it draws anything. That cannot change the ORDER of the
  objects that do draw.
- The **effect objects** (whirl, ice, song notes, damage popups) also live in OAM
  (`battle_tech_cyclone_fx.md` observes the whirl at oidx 8, i.e. inside the same entry-4-up space the
  combatants are allocated from) and are NOT part of this list; the compose loop at FE8B4 walks combatant
  entries, and where the effects are inserted is underived. They keep their fixed compose slots — with one
  forced move: the song notes used to be drawn between GATO and the other enemies, which is no longer a
  moment that exists, so they now draw immediately after the whole combatant pass. In GATO's fight (the
  only one with notes) they float above him and above nothing else, so the two placements render the same;
  a formation where a note passes over a nearer combatant would tell them apart, and none is captured.

## 5. The OBJ priority against the field's priority tiles (2026-09-26, user defects #13 / #18)

The per-fight priority the section above calls uniform is `$A5E3 = ($2989 & 10) | 20` (CF/FBAE), copied to all
eleven combatants' `$99B5,X` (and the restore copy `$9F3B,X`) by CC/E3F9, and OR'd into every cell's attribute by the
compose (CF/EB1E `$9930,X | $99A9,X`, X = cmb + $0C). The anim-script ops at C1/7555 (`LDA $80 / STA $99B5,X`, the
role's combatant or the `$A018` list) and C1/7595 (`$9F3B,X -> $99B5,X`) change and restore it per role. Forest: 20;
GATO and Manoria's cathedral: 30 (oracle, m81_nuns_lake: `$A5E3 = 30` by CF/FBB8 at f392).

Mode 1 layers OBJ priority 3 in FRONT of BG1/BG2 priority tiles and 2 behind them. The port's FG punch drew every
field priority tile over every combatant, whatever its priority -- the Naga-ettes went behind the altar's table and
the PCs behind the cathedral's floor tiles. `battleCombatantsRender` now records, per pixel, the priority of the
combatant whose cells won it (the pixels it changed, painted back to front), and the punch skips a pixel won by a
priority-3 cell. `CT_BATTLE_PRIOTRACE` counts the cell pixels over priority tiles (`in front` / `covered`); check
`battle-obj-priority-3-over-priority-tiles`. Not graded against the cartridge's picture: the cathedral fixture is an
s9x splice (no VRAM), and no attract fight puts a priority-3 cell over a priority tile. Open: an effect object carries
its own priority (`$AB5F,X`, the same default) -- the port records the combatant's for the effect cells it draws in the
same iteration.

## The boot: the field's OAM until the first compose (2026-11-15)

The compose (CF/E83A) is the fight's frame service's, and that service starts with the fight's NMI (`$7E` = 1, C1/0034's
JSL CD/0003): the boot's NMI (`$7E` = 0, CD/09F1) uploads no OAM and runs no compose. So from the fight's entry to the
first compose's upload the hardware OAM is the field's last one -- the sprites as C0/B2A5 walked the draw list on the
field's last frame (field_draw_list_order.md).

MEASURED on the rule's cartridge, playthrough leg 74 (the fight from f589; `--monitor 0770:4,0710:4,A028,98CA`):

| row | |
|---|---|
| f587 | the mirror's last field store (`$0770` = 88 AF 68 22: obj 12's first cell) |
| f591 | CF:FB86 `STZ $98CA` (the module's entry) |
| f638 | CF/FB94's clear; `$98CA` 01 (CC:F05B) |
| f639-f641 | `$98CA` 02, 03, 04 (the boot NMI's staged uploads CC/E000); `$7E` = 01 on f641 |
| f642 | the compose's first store (CF:EB60: `$0710` = 58 AF 40 22, cmb 3 at entry 4) and the band's seed `$CA1E/$CA1F` = FF / 17 |

The pictures f590-f643 keep OAM 28-43 = objs 12, 11, 10, 9 (the saved list's bucket 5E; the staging's back-map `$01A3` =
12 14 16 18, so slots 3, 2, 1, 0), then the party's objs 1, 2, 3 (bucket 46): cmb 6 in front of 5, 4, 3. From f644 the
compose's order: 3, 4, 5, 6 (a tie keeps the lower object in front). The port's band seed is on the same row (f642).

The port composed from the fight's first frame, so its boot showed the compose's order (162 px a picture where the four
reptites overlap, 54 pictures). fight_figures.c battleFieldOamOrder: while the compose shown is older than the band's arm frame
(CtBattleBootArmFrame), the combatants are ordered by the saved list's walk (the page C0/0918 copied to $7F:2000, the
priority group `$0F80 & 0C` first), each object mapped to its combatant by `$0197/$0199/$019B` and `$01A3+slot`. A
malformed chain keeps the compose's sort (a port-side guard).

Not modelled, not measured: an object of the field's list that is no combatant would stay on the cartridge's screen
through the boot; the port draws none (no such fight read yet).

## The boot: the field's PRIORITY too (2026-11-16)

The section above gave the boot's pictures the field's OAM order. Their cells' OBJ priority is the field's as well: the
fight's -- `$A5E3 = ($2989 & 10) | 20` (CF/FBAE), copied to `$99B5,X` / `$9F3B,X` for all eleven (CC/E3F9) -- gets into
OAM only where the compose rewrites the attribute (CF/EB46 `LDA $0702,X / AND #C1FF / ORA $36 / STA $0702,X`), and the
compose first runs on the band's arm frame.

MEASURED on the rule's cartridge, playthrough leg 61 (Truce Canyon, the fight from f2387; frames of the leg):

    f2377  the field's last store of the OAM mirror: entry 44 = 75 11 40 22 (object 11's first cell, priority 2)
    f2389  CF:FB86 STZ $98CA          f2442  $98CA = 01, $A5E3 = 30 (CF:FBB8), $99B5.. = 30 x11 (CC:E402)
    f2446  the compose's first store (CF:EB60): $0710 = 75 11 40 32; CE:F08D parks the field's cell ($07B1 = F0)
    OAM on f2387 .. f2447: entries 44-51 tiles 040-04E with attribute 22; on f2448 entries 4-11, the same tiles, 32

So for 60 pictures the upper enemy's wing is behind the foliage's priority tiles (OBJ 2 under BG1 / BG2 priority), and in
front from f2448. The port drew it in front from the fight's first picture (62 px each). fight_figures.c battleCmbObjPrio: inside
the field-OAM window a combatant's priority is the pair its field object's last template took (the saved page's
`$0C00,X` where no template is on record). Check field-picture-fight-boot-keeps-the-fields-priority-vs-cartridge.
Not measured: two halves of one object at different priorities through a boot.

## Host drawing notes (moved out of the source, 2026-12-10)

Comment blocks that stood in `src/render/battle_draw.c`, verbatim; the code keeps the ROM reference and points here.

* **The sprite z-order (section header)**

  ```
  ---- Battle sprite z-order (disasm/notes/battle_sprite_zorder.md) ----
  CF/E83F-E8B2 sorts the render objects by screen Y every frame. Objects 0x0C..0x16 (combatants 0..10) that are present
  (FE845 `LDA $96E9,Y` = $96F5[cmb], set by the boot's CC/E63D) get a body entry keyed by $1D17,obj = $1D23+cmb, the
  live screen Y (id | 0x40). A combatant whose $A5C1/$A5CD byte is set (an airborne or upper-body enemy, record
  E4:F600 +4 bit 7) gets a second entry keyed FE, always frontmost (id without bit 6). FE87B's selection sort puts the
  largest key first (ties keep the lower object in front; an absent object is not in the list at all), and the OAM
  cursor starts at entry 4 (FE8AF; 0-3 are the hand/bracket). Lower OAM index is in front, so PCs and enemies
  interleave by Y.
  The compose (CF/E8B4) walks the list front-first: the FE entry draws the cells and their effect objects (CF/EDB8 /
  CF/EDF7) and marks the object drawn ($1D39 = 80); the body entry then draws only the shadow (CF/EA8A) and, with
  bit 6, the afterimages (FE912).
  ```

* **The boot shows the field OAM** (`fightBootFigures` in src/app/field_fill.c draws its entries since; the recorder's own
  `g_bFieldOam` and `battleFieldOamOrder` are gone, 2027-01-02)

  ```
  Until the fight's first compose is on the screen the OAM is the FIELD's. The boot's NMI uploads no OAM (`$7E` = 0,
  CD/09F1) and the frame service's compose first runs on the frame of the band's arm (CF:EB60's first store of the
  mirror `$0700`, the row `$CA1E/$CA1F` take FF / 17), so the pictures of the boot show the field's last upload: the
  sprites in the order C0/B2A5 walked the draw list -- the bucket heads `$0E00,Y` from $7E down, each chain through
  `$0E81,X`, the priority group first (`$0F80 & 0C`, C0/B334) -- as C0/0918 saved the object page to $7F:2000 at the
  entry. MEASURED on the rule's cartridge, playthrough leg 74 (the fight from f589, four reptites on one foot line):
  the mirror's last field store is on f587, `$98CA` runs 01-04 on f638-f641, the compose's first store and the band's
  seed are on f642; the pictures f590-f643 keep OAM 28-43 = objs 12, 11, 10, 9 (the saved list's bucket 5E; slots 3, 2,
  1, 0 by `$01A3+slot`), then the party 1, 2, 3 (bucket 46) -- cmb 6 in front of 5, 4, 3 -- and from f644 the compose's
  (a tie keeps the lower object in front: 3, 4, 5, 6). The port drew the boot with the compose's sort (162 px a picture).
  The port draws the combatants at their staged places with their staged poses, which are the field's; an object of the
  field's list that is no combatant is not drawn (not measured: no such fight read yet).
  g_bFieldOam = the live page ($7E, with the save at +$12000) while the picture's sprites are the field's, else NULL.
  ```

* **`battleCmbObjPrio`**

  ```
  ...and the cells' OBJ PRIORITY in those pictures is the field's too. The fight's own -- `$99B5 + cmb`, CC/E3F9's copy of
  `$A5E3 = ($2989 & 10) | 20` (CF/FBAE) -- reaches OAM only through the compose (CF/EB46 `AND #C1FF / ORA $36`), so until
  its first upload every cell keeps the attribute its field object's template gave it (C0/CD47..: `$0C00,X` / `$0C01,X`).
  MEASURED on the rule's cartridge, playthrough leg 61 (Truce Canyon's fight from f2387): OAM 44-51, object 11's cells,
  read attribute 22 (priority 2) on f2387-f2447 and the same tiles at entries 4-11 read 32 on f2448, the picture after
  the compose's first store (CF:EB60, f2446); `$A5E3` / `$99B5..` take 30 on f2442. The enemy's wing stays behind the
  foliage's priority tiles for the boot's 60 pictures; the port drew it in front (62 px a picture).
  One priority a combatant: the pair's first byte. NOT MEASURED: an object whose two halves differ through a boot.
  ```

* **The combatant pass / `battleHiddenObj`**

  ```
  ---- Combatant pass, in the ROM's OAM order (battleObjOrder = CF/E83F's Y sort) ----
  One walk over the sorted list, front-first, painted back-first (the compositor puts the last blit on top; the SNES
  puts the lowest OAM index on top). Every per-combatant layer is offered each combatant in turn and filters itself on
  BATTLE_ZSKIP, so PCs and enemies interleave by screen Y. Inside one iteration the layers of the same combatant keep
  their order (stance -> entrance -> idle -> swing -> victory).
  CF/FE28 `LDA $9FF7,X / BNE skip`: a combatant whose hide flag is set builds no OAM at all (the run-off program's
  CD/2A8B increments the eight enemy flags). Read in a live fight only (the boot wipe CF/FB92 has zeroed a seed's
  leftovers there; the static WRAM render has no such wipe). The first frame an object drops is traced (CT_BATTLE_TRACE).
  ```

* **`battleShadowRender`**

  ```
  The ground shadow, CF/EA8A: `LDA $A5CC,X / BEQ none / LDA $9FEB,X / BNE none` (X = combatant + 0x0C, so $A5D8 and
  $9FF7 per combatant), then one large OAM entry at ($1D0C - 8, $1D23 - 4) (the bare foot, no $A4AF), name $02,
  attribute $A5E3 | $9F46. The script's `D0` sets the byte and `D1` clears it (battle.c). Its OAM slots come after
  every combatant's cells, so the shadows lie beneath every sprite; between themselves the later slot is the lower,
  the front combatant's, drawn first here.
  Not derived: OBJ palettes other than 1 (FF:9E0A, colours 13-15); with another (CD/1B90's `EOR #08`) nothing is drawn.
  ```

* **`battleShadowRender`, the attribute's palette**

  ```
  The attribute's palette: `$A5E3 | $9F46`, 1 from the boot (CC/E37D `$9F46` = 02) -- and 5 while CD/1B8B's `EOR #08`
  holds bit 3 of `$9F46`. MEASURED on the rule's cartridge, playthrough leg 95 (Magus's fight, action `$9877` 9F): OAM 20,
  Magus's shadow (`$A5DB` 01), is tile 002 at (120,124) attribute 3A, its pixels palette 5's colour 15 (CGRAM DF,
  (5,5,5)) on f14400 and through the holes of his robe on f17100; the port drew the shadow in palette 1 only and left it
  out (58 px / 3 px). Palette 1 is FF:9E0A's tail as before; another is read from the page the NMI uploaded.
  The attribute is the one the compose wrote, as the cells' (h->shadowAttrShown): program op C9 flips `$9F46` bit 3 on
  one frame and E1 swaps the palette rows 1-3 / 5-7 on the next, after that frame's compose and before its upload --
  read live, the shadow was a frame ahead of its colours. MEASURED on the rule's cartridge, a Lavos replica fight
  (the end's leg, f1198-f1200): `$9F46` 0A from f1199 (CD/1B93), the page's `$23BE` 14A5 from f1200 (D1/E72E), OAM 16
  attribute 32 on f1199 and 3A on f1200; the port drew 3A with the unswapped row for a frame (36 px).
  ```

* **`battleShadowEntry`**

  ```
  A combatant's ground shadow inside the walk. CF/EA8A is the LAST thing of a combatant's entry (CF/E906, after its
  cells): one OAM entry behind its own combatant and in front of every entry after it -- and an OBJ like any other to
  the screens: its attribute `$A5E3 | $9F46` carries the fight's OBJ priority, so with priority 3 it is in front of the
  arena's BG1 / BG2 priority tiles (the foreground pass below reads g_bObjPrioMask). MEASURED on the rule's cartridge:
  GATO's won fight f458, the OAM is Crono's cells 4-7, his shadow 8 (tile 002 at (126,136)), Marle's cells 12-15, a
  number's row 16-19, GATO's 20-31; playthrough leg 95 f15000 (Magus's fight, `$A5E3` 30; his script's D0 sets `$A5DB`
  on row f14190 and nothing clears it), Magus's cells 16-19 and his shadow 20, tile 002 at (112,107) attribute 32 -- on
  the floor's priority tiles. The port laid every shadow beneath every combatant and left its pixels unmarked: the
  foreground pass painted the floor over Magus's (42 px on every picture of the fight from there).
  ```

## Source notes (moved out of the source, 2026-12-10)

Detail that stood as comments in `src/core/battle/battle.c`; the code keeps the ROM reference and points here. Each entry is
the comment as it stood.

* **The status icon's tiles and the ground shadow (above `ROM_BATTLE_SHADOW_TILE`).**

      The icon's 4bpp tile data, mirroring CtBattlePcSheetTile's shape. vramTile is the full 0x1xx name.
      The ground shadow (CF/EA8A, drawn while $A5D8,X is set and $9FF7,X is clear): one 16x16 OAM entry at
      ($1D0C-8, $1D23-4), name $02, attribute $A5E3 | $9F46 (priority 3, OBJ palette 1). VRAM names $02/$03 match
      D1/5E82 (32 bytes each), found by byte search on a capture; the upload routine is not derived. Names
      $12/$13 are blank. OBJ palette 1's colours 13-15 come from the boot's copy CC/E6D5 (FF:9E0A -> $213A).

* **OBJ on both screens: the sub-pixel mask (the host's compose)** (`src/app/field.c`). (OBJ on both screens: the
  priority-1 pixels -- BG3's, above every OBJ, and BG1's / BG2's, above an OBJ of priority 2 or less. A priority-0
  pixel over an OBJ of priority 0 / 1 stays the stencil's, drawSprite -- on the field. A fight's sprites are plot()'s,
  each with its cells' own priority (`$99B5 + cmb`), and every BG pixel that beats one is in the mask. MEASURED on the
  rule's cartridge, playthrough leg 67 (Masa & Mune's tornado, f32382 on): TM 13, TS 10, CGWSEL 02, CGADSUB 07 on the
  arena's lines, and the enemy's twelve OAM entries go from attribute 38 to 08 -- priority 0, under BG1 and BG2 at
  either priority; it shows as the sub pixel added to the cave's, where the port drew it opaque on top (1474-2066 px a
  picture).)
* **A priority tile over a sprite that is the sub pixel** (`src/app/field.c`). (the sprite under it is its sub pixel,
  mixed -- with OBJ on BOTH screens: the tile is the main screen's and the sprite showed through it. With OBJ on the
  sub screen ALONE the tile is on the sub screen with the sprite and beats it there like anywhere: the sub pixel is
  the tile's. MEASURED on the rule's cartridge, playthrough leg 43 (Arris Dome's info centre: TM 04, TS 13, CGWSEL 02,
  CGADSUB 44, the room seen through BG3): Marle fallen, OAM 4-7 at y 159, attribute 2E, over BG1 tiles of priority 1
  -- not on the picture, where the port showed her whole: 391 px on f600, 231 on f620.)
* **A priority tile's pixel is the composed arena's** (`src/app/field.c`). The tile's pixel is the arena's as composed,
  not the raw tile: a priority tile is a BG1 / BG2 pixel like any other to the rows' colour math. Measured on the
  rule's cartridge, GATO's song (gato_wait, f1049-f1230): the beam -- BG3 on the sub screen added to BG1 / BG2,
  CGADSUB 03 -- tints the tree's canopy and the tent's edge at the top of the cone, where the raw tiles left 443 px a
  picture (lines 0-14, x 150-185) untinted. The port's BG3 map and tiles are the cartridge's VRAM word for word.
* **Cells of OBJ priority 0 / 1 under the arena's layers** (`src/app/field.c`). ...and a cell of OBJ priority 0 or 1 is
  behind EVERY BG1 / BG2 pixel, the low-priority tiles' too (mode 1: OBJ3 > BG1H > BG2H > OBJ2 > BG1L > BG2L > OBJ1 >
  BG3H > OBJ0 > BG3L): it shows only where the main screen has neither -- the backdrop, BG3, or where a window took
  the layers away. MEASURED on the rule's cartridge, playthrough leg 159 (the Lavos Core calls its bits back): `$99B8`
  / `$99BC` 00 from f65310 -- the two enemies' attribute 08, OBJ priority 0 -- with TM 11 and no window until f65408:
  they are not on the picture until the discs open on the backdrop; the port drew them over BG1 (1822 px on f65400).
  With OBJ on the sub screen ALONE (TM without OBJ, the math on) the cell is a sub-screen pixel, so it is the SUB
  screen's BG pixel that beats it: an OBJ of priority p loses where the sub screen's top BG pixel is above it
  (CtFieldSceneObjLevels' level > p). MEASURED on the rule's cartridge, playthrough leg 22 (Manoria's cathedral, the
  fight's boot f1143-f1195: the field's last OAM): TM 04, TS 13, CGWSEL 02, CGADSUB 24 -- object 10's cells (OAM 104 /
  106, attribute 03: priority 0, the Naga-ette parked under the right-hand nun) are under BG1's carpet on the sub
  screen and not on the picture; the main screen has only BG3 there, and the port drew them (34 px).

## Off the screens (2026-12-26)

The fight's `$212C` / `$212D` are HDMA channel 4's: every arena line of `$C91B` reads the record `$BE8D` (TM TS TMW TSW),
which D1/E7AF-E7B8 copies from the staged `$BE89` each NMI; the HUD band's lines read `$C02B`. An effect's program
stages them (ops 9D CD/3032, A0 CD/3017). With bit 4 off TM no sprite is on the main screen: the fighters, the bracket,
the hand and the numbers are all gone, whatever the OAM holds. (With bit 4 on TS they still reach the picture where
CGWSEL adds the sub screen, bit 1, and CGADSUB takes a layer.) The port took that byte for the arena's layers alone and
drew the sprites always.

MEASURED on the rule's cartridge, Queen Zeal (B0), action 8F, at its white flash: `$BE89` 07 -> 13 and `$BE8D` 17 -> 07 ->
13 on three frames, CGWSEL 00. The picture of the middle one has no sprite; its OAM is as on the frames beside it.
Check `battle-sprites-off-the-main-screen-vs-rule-cartridge`.
