// door_chest.c - the room's doors and chests (door_chest.h).
#include "door_chest.h"
#include <stdio.h>
#include <stdlib.h>
#include "plain_post.h"
#include "field_vm.h"
#include "move.h"        // g_ctVramSink, g_ctVramMapDma
#include "field_ram.h"
#include "battle_ram.h"
#include "room_irq.h"
#include "room_map.h"
#include "lead_collide.h"

// ---- The field's own SFX poster: C0/1B90, and its one-instruction sibling C0/1BA7 ----
// $1E01 = the id ($FC, or $FB at 1BA7), $1E02 = the lead's screen X low byte ($0A00,Y with Y = $97) as the pan, $1E00 =
// $19 last, then `JSL $C7:0004`. Unthrottled: it never touches $0D76, so it does not go through fieldMenuSfx. The ids
// are the ones cold init seeds at C0/0C50-0C5A: $01FC = 0x53 (door), $01FB = 0x65 (chest).
// disasm/notes/field_door_chest_sfx.md.
int g_fieldSfxPosts = 0;
void fieldSfxPost(uint8_t* m, uint32_t idAddr, const char* what) {
  if (!m) return;
  m[BR_SOUND_CMD + 1] = m[idAddr];                              // 1B90/1BA7 -> 1B92
  m[BR_SOUND_CMD + 2] = m[FV_OBJ_SCREEN_X + m[FV_PARTY_LEAD]];                  // 1B95 LDY $97 / 1B97 LDA $0A00,Y / 1B9A
  m[BR_SOUND_CMD] = 0x19;                                   // 1B9D / 1B9F
  CtPlainPost(m);                                 // 1BA2
  g_fieldSfxPosts++;
  if (getenv("CT_FIELDSFX"))
    printf("fieldsfx: %s -> cmd=19 id=%02X pan=%02X posted (C0/1B90, unthrottled)\n",
           what, m[BR_SOUND_CMD + 1], m[BR_SOUND_CMD + 2]);
}

// The IRQ's half, C0/EFD6-F05D: the four words.
void fieldChestVram(uint8_t* w7, int ci, int fam) {
  int Y = ((ci & 0xFF) * 2 - w7[FR_CAM_LEFT] + w7[FR_TILEMAP_ORIGIN]) & 0x3F, X = (((ci >> 8) & 0xFF) * 2 - w7[FR_CAM_TOP] + w7[FR_TILEMAP_ORIGIN + 1]) & 0x1F;
  int base = w7[FR_TILEMAP_VRAM_ADDR] | (w7[FR_TILEMAP_VRAM_ADDR + 1] << 8), rec = fam ? 0xBF08 : 0xBFF8;
  g_ctVramMapDma = 1;
  for (int k = 0; k < 4; k++) {
    int y = (Y + (k & 1)) & 0x3F, x = (X + (k >> 1)) & 0x1F;
    if (g_ctVramSink) g_ctVramSink(base + x * 32 + (y < 0x20 ? y : y - 0x20 + 0x400), w7 + rec + k * 2, 2);
  }
  g_ctVramMapDma = 0;
}

// A door / chest handler writes its block to VRAM itself (C0/0D78..1454, C0/1705), words the port's image does not
// take: BG1's cells of those metatiles are no longer known (the picture there is the map's). A chip stands at the
// tilemap's origin ($1D99 / $1D9A) plus its distance from the window's first ($1D0A / $1D0E), C0/7F9A.
// (fieldVramSink: field_caption.h)
// The chest handler's half, C0/16E5-1701: the lid's family into $0161 (0 = $FE, 1 = $E0) and the WRAM map's cell
// $7E:3000,X bumped (the edge streamer builds from it). Returns the family, -1 for a cell that is no lid (16FE BRA
// ->1770: no request). The four tilemap words (C0/1705-1767) and the IRQ arm C0/EFD6: field_treasure_chests.md.
int fieldChestBump(uint8_t* w7, int ci) {
  int v = w7[FR_MAP_BG1_CELLS + (ci & 0xFFFF)];
  w7[FR_IRQ_CHEST_FAMILY] = (uint8_t)(v != 0xFE);                               // 16E5 STZ $61 / 16F8 INC $61
  if (v != 0xFE && v != 0xE0) return -1;
  w7[FR_MAP_BG1_CELLS + (ci & 0xFFFF)] = (uint8_t)(v + 1);
  return v == 0xE0;
}

void fieldDoorService(CtWram* wram, int frameNo, int trace) {
  uint8_t* const s = CtWramSys(wram);
  // The door machine, C0/0D3E. The collision commit raises $0117 bit 4 with the tile index in $015B when the tile
  // has prop1 bit 4 (C0/9D35, collision.c). The consumer clears the bit and bumps the door's block (CtWramDoorOpen =
  // the five C0/0D78..1454 handlers).
  if (g_collRam[FR_TRANSFER_REQ] & 0x10) {
    g_collRam[FR_TRANSFER_REQ] &= (uint8_t)~0x10;            // 0D45 LDA #10 / TRB $17
    int di = g_collRam[FR_DOOR_REQUEST_TILE] | (g_collRam[FR_DOOR_REQUEST_TILE + 1] << 8);
    // 0D49 JSR C0/28C0: the request's tile goes into the opened-door list at $7F:1CC8 -- for every request, before
    // the dispatch looks at the metatile -- which C0/28E1 walks after the next fresh map (the menu's or a battle's
    // reload) to open the door again. Then 0D4C: the handler bumps the map in WRAM, the $7E:3000 the ROM's own
    // readers see (C0/28E1 among them), and the render's copy takes the bumped cells from it.
    CtWramDoorListAppend(wram, di);
    if (getenv("CT_DOORLIST")) { printf("doorlist: f%d C0/28C0 tile %04X", frameNo, di & 0xFFFF);
                                 fieldDoorListPrint(s); printf("\n"); }
    // The handler reads the WRAM map (0D4C `LDX $5B / LDA $7E3000,X`), so the WRAM decides, and the render's copy takes
    // the bumped cells from it (rows r-2..r and columns c-1..c+1 cover all five handlers). This also covers a door a
    // script drew into the WRAM map (e.g. the Manoria cathedral's after the organ), which the render's copy lacks.
    int dv = s[FR_MAP_BG1_CELLS + (di & 0xFFFF)];             // 0D4E LDA $7E3000,X: the kind
    int opened = CtWramDoorOpen(wram, di);                    // 0D4C LDX $5B
    // The block's words are the IRQ's to write (fieldIrqMapJobs): the handler leaves the kind in $0160 (0D90 `STZ $60`,
    // 0E8B / 1043 `LDA #01`, 1215 / 14A0 `LDA #02`) and asks -- `LDA #10 / TSB $5F`.
    if (opened) { 
      s[FR_IRQ_DOOR_KIND] = (uint8_t)(dv == 0xE6 ? 0 : (dv == 0xEC || dv == 0xEE) ? 1 : 2);
      s[FR_IRQ_MAP_JOBS] |= 0x10; g_irqDoorIdx = di; }
    // The door sound belongs to the handlers, not to the request: `JSR C0/1B90` sits inside each of the five
    // after the metatile bump (C0/0D92, 0E8F, 1040, 1212, 149D, its only callers in bank C0), so it fires when a
    // handler matched, which is what CtWramDoorOpen returns.
    if (opened) fieldSfxPost(s, 0x01FC, "door");
    if (trace) fprintf(stderr, "[door] tile(%d,%d) opened=%d\n", di & 0xFF, (di >> 8) & 0xFF, opened ? 1 : 0);
  }
  // ...and the same routine's chest arm (C0/16DC gates on $0117 bit1, the treasure probe's own
  // request at C0/1E4C, with the tile in $015D). One metatile, id $FE->$FF or $E0->$E1.
  if (g_collRam[FR_TRANSFER_REQ] & 0x02) {
    g_collRam[FR_TRANSFER_REQ] &= (uint8_t)~0x02;            // 16E9 LDA #02 / TRB $17
    // The chest sound is unconditional, unlike the door's: `16EB JSR C0/1BA7` sits between the TRB and
    // `16EE LDX $5D`, before the $FE/$E0 metatile test, so it fires on the request whether or not the tile
    // is a chest lid.
    fieldSfxPost(s, 0x01FB, "chest");
      int ci = s[FR_CHEST_REQUEST_TILE] | (s[FR_CHEST_REQUEST_TILE + 1] << 8);
    int bumped = fieldChestBump(s, ci) >= 0;              // 16EE LDX $5D .. 1701: the WRAM cell
    if (bumped) {
      s[FR_IRQ_MAP_JOBS] |= 0x02; g_irqChestIdx = ci;                   // 176C LDA #02 / TSB $5F: the lid's words are
    }                                                                        //   the IRQ's (fieldIrqMapJobs, C0/EFD6)
    if (getenv("CT_CHESTDBG")) fprintf(stderr, "chest: tile(%d,%d) bumped=%d\n", ci & 0xFF, (ci >> 8) & 0xFF, bumped);
  }
}
