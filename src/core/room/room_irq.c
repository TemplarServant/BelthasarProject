// room_irq.c - what a room's screen interrupt does after the picture (room_irq.h).
#include "room_irq.h"
#include <stdio.h>
#include <stdlib.h>
#include "vram_image.h"
#include "door_chest.h"
#include "tileanim.h"
#include "field_ram.h"
#include "battle_ram.h"

// The field's IRQ, C0/ECCC: on a frame that left $0153 bit 0 set, C0/ED08 `JSL FD/FFFD` -> FD/E022 (else C0/ED15, the
// other uploads); nothing while $010F bit 7 is set (C0/ECD5). It also fires under the synchronous fades (C0/193E,
// C0/0CCE, C0/2824). Returns 1 when a character changed. CT_TILEANIMTRACE=1: one line per call. field_bg_anim.md.
// The decision box's hand, C0/ED15's first job (`LDA $63 / BMI ->ED24 / JSR C0/F05E`), only on a frame whose $0153
// bit 0 is clear (C0/ECFC-ED03): F05E puts the hand at the window line $0163 names (0-3); any other value clears all
// four and sets $0163 = 80. g_dlgHandRow = the line F05E last wrote (-1: none).
// field_doors_occluders_decisionbox.md.
int g_dlgHandRow = -1;

void fieldIrqHand(uint8_t* w) {
  if (w[FR_DECISION_CURSOR_LINE] & 0x80) return;
  if (w[FR_DECISION_CURSOR_LINE] < 4) { g_dlgHandRow = w[FR_DECISION_CURSOR_LINE]; return; }
  g_dlgHandRow = -1;
  w[FR_DECISION_CURSOR_LINE] = 0x80;
}
// C0/ED15's map jobs, after the hand: `ED24 LDA $5F / BIT #10` a door's block (`EFCC LDA #10 / TRB $5F`), else `EFD1
// BIT #02` a chest's lid (EFD6, `F059 LDA #02 / TRB $5F`). The main loop's handlers only ask (TSB $5F): the block is
// on screen from the first IRQ that finds $0153 bit 0 clear. The cells are the port's; a state loaded between a
// request and its IRQ falls back on $015B / $015D. field_doors_occluders_decisionbox.md.
int g_irqDoorIdx = -1, g_irqChestIdx = -1, g_irqMapDirty;
int fieldIrqMapJobs(uint8_t* w, const CtRoomIrqOut* out) {
  if (w[FR_IRQ_MAP_JOBS] & 0x10) {                                          // ED24 LDA $5F / BIT #10
    int di = g_irqDoorIdx >= 0 ? g_irqDoorIdx : (w[FR_DOOR_REQUEST_TILE] | (w[FR_DOOR_REQUEST_TILE + 1] << 8));
    int c = di & 0xFF, r = (di >> 8) & 0xFF;
    fieldRingForgetRect(w, c - 1, r - 2, c + 1, r);
    if (out && out->cells) out->cells(out->ctx, w, 0, di);
    w[FR_IRQ_MAP_JOBS] &= (uint8_t)~0x10; g_irqDoorIdx = -1;                // EFCC LDA #10 / TRB $5F / RTS (THE IRQ'S MAP JOBS)
    return g_irqMapDirty = 1;
  }
  if (w[FR_IRQ_MAP_JOBS] & 0x02) {                                          // EFD1 BIT #02
    int ci = g_irqChestIdx >= 0 ? g_irqChestIdx : (w[FR_CHEST_REQUEST_TILE] | (w[FR_CHEST_REQUEST_TILE + 1] << 8));
    fieldChestVram(w, ci, w[FR_IRQ_CHEST_FAMILY] != 0);                         // EFD6 LDA $61 / BNE ->F01C
    if (out && out->cells) out->cells(out->ctx, w, 1, ci);
    w[FR_IRQ_MAP_JOBS] &= (uint8_t)~0x02; g_irqChestIdx = -1;               // F059 LDA #02 / TRB $5F
    return g_irqMapDirty = 1;
  }
  return 0;
}

int fieldIrqTiles(uint8_t* w, int frameNo, const CtRoomIrqOut* out) {
  if (!w || (w[FR_IRQ_SERVICE_OFF] & 0x80)) return 0;
  if (!(w[FR_HDMA_BUILD_FLAGS] & 0x01)) { fieldIrqHand(w); return fieldIrqMapJobs(w, out); }   // C0/ED03 JSR C0/ED15
  fieldTileAnimRun(w, frameNo, out); return 0;
}
// The battle's IRQ, D1/FE97 (installed by D1/F1B0, kept by CD/0418 through the exit tail): after the force blank,
// `LDA $7C / AND #01 / BNE ->FED3` -- an even $7C runs D1/FE4C, an odd one `LDA $7E:CD02 / BNE / JSL FD/FFFD` =
// FD/E022, without the field IRQ's $0153 gate. $7C is the fight's NMI count (D1/E7E7; zeroed at D1/F253).
// field_bg_anim.md, "Source notes".
int fieldBattleIrqTiles(uint8_t* w, int frameNo, const CtRoomIrqOut* out) {
  if (!w || !(w[BR_NMI_FRAME_COUNT] & 1) || w[BR_PAUSED]) return 0;
  fieldTileAnimRun(w, frameNo, out); return 0;
}

void fieldTileAnimRun(uint8_t* w, int frameNo, const CtRoomIrqOut* out) {
  CtTileAnimRun(w, out->dma, out->ctx);
  { static int tr = -1; if (tr < 0) tr = getenv("CT_TILEANIMTRACE") ? 1 : 0;
    if (tr) { printf("tileanim f%d 051D=%02X 05B0=", frameNo, w[FR_TILEANIM_TICK]);
              for (int k = 0; k < 60; k++) printf("%02X", w[FR_TILEANIM_REC + k]);
              printf("\n"); } }
}
