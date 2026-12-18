# Names tables for tools/name_offsets.py (P1, docs/DECOUPLING_PLAN.md)

- `field_vm.json`: the field VM's bytes, every name an existing one (`expr`), so applying it adds nothing to a header.
  For `src/move.c`, `src/ct_vm.c`, `src/ct_vm_*.c`, `src/collision.c`, `src/player.c`, `src/objslot.c`, `src/oam.c`
  (not applied there yet). Apply in one call per file:

      python tools/name_offsets.py tools/name_tables/field_vm.json --header src/field_vm.h \
          --also src/field_ram.h,src/menu_ram.h,src/world_ram.h,src/seq_ram.h,src/battle_ram.h \
          --files src/move.c --arrays 'r,s,w,ram,m,mem,sc->mem->s,mem->s,m->s' --image 'r,s,w,ram,m,mem,sc->mem->s,mem->s,m->s'

  Leave as numbers by hand: `sc->raw[...]` / `raw[...]` (the script heap: `0x1781` in `ct_vm.c` must not take
  `FV_OBJ_ANIM_ONCE_ID`), `move.c`'s `gBg*` buffers, `ctLoaderTbl`'s `r[0x0100 + dp ...]` (the direct-page base), and
  `0x10000 + ...` in `move.c` (the `$7F` base, four meanings). Skipped entries say why in `skip`.
- `field_vm_held.json`: 24 entries held back for review -- the two medium ones and the addresses another engine names
  differently (`$0D00`, `$0F00`, `$0F01`, `$0A00`, `$1580`, `$0920`, `$C800`, `$1D24-$1D29`, `$1D37-$1D3A`) with the
  entries built on them. Each has its derivation in `comment` / `source`.
