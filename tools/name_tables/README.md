# Names tables for tools/name_offsets.py (P1, docs/DECOUPLING_PLAN.md)

- `field_vm.json`: the field VM's bytes, every name an existing one (`expr`), so applying it adds nothing to a header.
  For `src/core/room/move.c`, `src/core/room/ct_vm.c`, `src/core/room/ct_vm_*.c`, `src/core/room/collision.c`, `src/core/room/player.c`, `src/core/room/objslot.c`, `src/render/oam.c`.
  Applied 2026-12-18 (objects identical, `tools/obj_identity.py`; `objslot.c` and `ct_vm_window.c` had no site). The
  script does not add includes: a file that takes an `FR_` / `MR_` / `WR_` / `BR_` name needs its header by hand.
  To apply again after an edit, one call per file:

      python tools/name_offsets.py tools/name_tables/field_vm.json --header src/core/room/field_vm.h \
          --also src/core/room/field_ram.h,src/core/menu/menu_ram.h,src/core/world/world_ram.h,src/core/stages/seq_ram.h,src/core/battle/battle_ram.h \
          --files src/core/room/move.c --arrays 'r,s,w,ram,m,mem,sc->mem->s,mem->s,m->s' --image 'r,s,w,ram,m,mem,sc->mem->s,mem->s,m->s'

  Leave as numbers by hand: `sc->raw[...]` / `raw[...]` (the script heap: `0x1781` in `ct_vm.c` must not take
  `FV_OBJ_ANIM_ONCE_ID`), `move.c`'s `gBg*` buffers, `ctLoaderTbl`'s `r[0x0100 + dp ...]` (the direct-page base), and
  `0x10000 + ...` in `move.c` (the `$7F` base, four meanings). Skipped entries say why in `skip`.
- `field_vm_held.json`: the two medium entries held back for review (`$01C9`, the OAM passes' piece countdown, and
  `$04C2`, the roster search's limit), each with its derivation in `comment` / `source`. The 22 high ones held with
  them (`$0920`, `$0A00`, `$0D00`, `$0F00`, `$0F01`, `$1580`, `$1D24-$1D29`, `$1D37-$1D3A`, `$C800` and the entries
  built on them: addresses another engine names differently) were checked against the disassembly and applied
  2026-12-18; their names are in `src/core/room/field_vm.h` and their rows in `field_vm.json`.
