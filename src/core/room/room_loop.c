// room_loop.c - the ways into and out of the room's main loop (room_loop.h).
#include "room_loop.h"
#include "room_map.h"
#include "treasure.h"
#include "vram_image.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "world_ram.h"

int roomDefeatStep(CtDefeat* d, uint8_t* wr, int* screen) {
  if (d->phase == DEFEAT_NONE) { d->phase = DEFEAT_WAITS; d->bri = *screen; }        // armed the frame the battle resolved
  if (d->phase == DEFEAT_WAITS && wr && (wr[FR_PAD_DECODED_NEW] | wr[MR_PAD_NEW])) d->phase = DEFEAT_FADES;   // (a) 02A0-02A8
  if (d->phase != DEFEAT_FADES) return 0;
  if (d->bri <= 0) return 1;                                                         // (b) 02B1 BEQ ->02C3
  d->bri--; *screen = d->bri; if (wr) wr[FR_INIDISP_SHADOW] = (uint8_t)d->bri;       // (b) 02B5 DEC $19
  return 0;
}

void roomRebootPlaces(uint8_t* wr) {
  wr[WR_RETURN_LOCATION] = wr[MR_FIELD_LOCATION]; wr[WR_RETURN_LOCATION + 1] = wr[MR_FIELD_LOCATION + 1];       // 3B79 LDX $00 / 3B7B STX $05
  wr[WR_RETURN_TILE_X] = wr[MR_FIELD_LEAD_TILE_X]; wr[WR_RETURN_TILE_Y] = wr[MR_FIELD_LEAD_TILE_Y];       // 3B7D LDX $02 / 3B7F STX $07
  wr[WR_RETURN_FACING] = wr[MR_FIELD_LEAD_FACING];                              // 3B81 LDA $04 / 3B83 STA $09
  wr[MR_FIELD_LOCATION] = wr[FR_DEST_LOCATION]; wr[MR_FIELD_LOCATION + 1] = wr[FR_DEST_LOCATION + 1];       // 3B85 LDX $12 / 3B87 STX $00
  wr[MR_FIELD_LEAD_TILE_X] = wr[FR_DEST_TILE_X]; wr[MR_FIELD_LEAD_TILE_Y] = wr[FR_DEST_TILE_Y];       // 3B89 LDX $14 / 3B8B STX $02
  wr[MR_FIELD_LEAD_FACING] = wr[FR_DEST_FACING];                              // 3B8D LDA $16 / 3B8F STA $04
}

int roomLeaveFadeStep(CtLeaving* f, int asked, int warps, uint8_t* wr, CtScene* vm, int* screen) {
  f->go = 1;
  if (!asked) { f->step = LEAVE_NONE; return 0; }
  if (!f->step) f->step = CtSceneFfFading(vm) ? LEAVE_FADES : LEAVE_JUMPED;   // first sight: it may have jumped inside its own frame
  if (f->step != LEAVE_FADES) {
    if (f->step == LEAVE_BLACK) f->step = LEAVE_JUMPED;      // the frame after the jump: the target starts
    return 0;
  }
  const int b = wr ? wr[FR_INIDISP_SHADOW] : 0;
  if (b >= 1 && b < 0x80) {                                  // 3FCD BPL taken -> 3FC1
    wr[FR_INIDISP_SHADOW] = (uint8_t)(b - 1); CtSceneSyncBright(vm);   // DEC $19
    fieldColourRecords(wr);                                  // JSL FD/FFF7 (FD/E39C)
    *screen = b - 1;
  } else { f->step = LEAVE_BLACK; *screen = 0; }             // 3FD3: the jump's frame (C0/0B4E, black)
  // The $FD warp's first frame: C0/3FD3 `JSR C0/0B4E`, `LDX #06FF / TXS`, C0/3FE8.. `JML $FD:FFF1` and FD/DB97's setup all
  // run in the frame whose head found `$19` at 0 -- the warp's program opens on the jump's frame, not on the one after.
  // MEASURED, the rule's cartridge: playthrough legs 105 (f1333) and 37 (f3106).
  f->go = f->step == LEAVE_BLACK && warps;
  return 1;
}

int roomRampStep(uint8_t* wr, CtScene* vm, int skip, int* bri) {
  int b = wr ? wr[FR_INIDISP_SHADOW] : *bri;
  // 2848 `JSR C0/286C / BNE ->2866`: C0/286C ends `LDA $1E / RTS`, so a location entered by op 0xDE/0xDF
  // ($011E = 1) runs no ramp: $0119 stays what the load left (0, C0/0BA2) and the scene lights itself, by its
  // own `F0 F4` (C0:1F3F, loc 0AD) or by a wipe (`FF 93` with C0/22D8 holding `$19 = 0F`, loc 01C; ct_vm.c
  // ctWipeFrame).
  if (skip) {                             // 284B BNE ->2866 (latched at the load, above)
    if (wr) wr[MR_FIELD_LOAD_RAMP_SKIP] = 0;                     // 2866 STZ $1E
    wr[FR_PLAY_CLOCK_PAUSE] = 0;                              // 2868 STZ $0407
    *bri = 15;         // the scene's own $0119 (sc->bright) is what shows
    CtSceneSyncBright(vm);
    return RAMP_SKIPPED;
  }
  else if (b >= 0x0F) {                                // 2860: the $0F iteration has already run -> main loop
    if (wr) wr[MR_FIELD_LOAD_RAMP_SKIP] = 0;                     // 2866 STZ $1E
    *bri = 15;         // ($0119 is $0F here -- the screen is up)
    return RAMP_DONE;
  }
  // The loop's C0/00BF can make a script's `JSL $C7:0004` whose handshake holds the CPU in C7's poll (C7/0A74-0A77)
  // for frames: the iteration has not come back round to 284D. And on the frame it returns C0/EC60 still waits (`INC
  // $0152`, the NMI clears it): 284D is the next frame's. Measured on route leg 00: load_ramp_gate.md.
  else if (CtSceneMainLoopParked(vm)) { }       // (still inside that iteration's C0/00BF: no INC)
  else { b = (b + 1) & 0xFF;                      // 284D INC $19
         if (wr) wr[FR_INIDISP_SHADOW] = (uint8_t)b;
         CtSceneSyncBright(vm);                 // one byte: an init `F0 00` is ramped up by this INC,
                                                  // so an armed `F0 F4` finds its target met (loc 2: C0:1F59
                                                  // clears $0118 on the first main-loop frame, f77)
         *bri = (b > 15) ? 15 : b; }
  return RAMP_GOES_ON;
}

void roomFreshEntry(CtWram* wram, CtScene* vm, const CtRoomEntry* ask, double* px, double* py) {
  // The ROM's order (objpal_allocator.md sec 8): the scene load C0/56B0 places every object through its script-init
  // runner C0/5709, and only then does the location entry C0/286C set the camera (0A50 -> 74A6 -> 7506/7553) and sweep
  // the palette slots (2881 -> C0/B0E6). The lead is placed here first, as C0/5709 does, unless its own fn0 placed it
  // (C0/42B8's arrival into $1800/$1880, or a later `8B`/`8D`: ct_vm_objload.c pcLeadInitArm); the camera still takes the arrival
  // tile (C0/7553 reads $0103).
  int arrTX = (int)*px / 16, arrTY = (int)*py / 16;
  { int L = CtScenePlayerObj(vm);                    // (a harness's own placement wins)
    if (ask->placed || !CtSceneLeadScriptPlaced(vm, L, px, py))
      CtSceneSetActorPosF(vm, L, *px, *py); }            // the ROM's C0/5709 lead placement
  // The C0/7506 entry law alone (C0/A385-A4FB's BG2/BG3 scroll was decoded in fieldLoad, before the init, with the map). Not
  // over a restored F5 snapshot, whose camera is where the room had scrolled to: the lead's tile rounded put it a tile off. Nor
  // the tilemaps built for that camera, below: the picture is the restored WRAM's map's (fieldMapFromWram), as after F9.
  if (!ask->restored) CtSceneLoadCameraEntry(vm, arrTX, arrTY);
  fieldDoorListApply(wram, "load", ask->frameNo);         // C0/286C's first JSR (the list C0/28AA just emptied)
  if (fieldPaletteText(CtWramSys(wram))) ask->window(ask->ctx);            // C0/2887 JSR C0/70E9: the text palette and the page copy
  fieldChestPrebumpWram(CtWramSys(wram), CtWramGlb(wram), ask->loc, ask->cols, ask->rows);   // ...then 0A50 -> A712
  if (ask->restored) g_fieldVramFillPending = 0;
  else ask->tilemaps(ask->ctx);               // C0/0A73-0AC0: the entry builds the tilemaps and DMAs them
  fieldPassObjSlots(CtWramSys(wram));                                 // C0/2872 JSR C0/6F79
  // C0/2881 -> C0/B0E6, needs both of the above. Not over a restored F5 snapshot: the sweep is a location load's, and the
  // snapshot already holds what it wrote ($0F00, the slots, the animation timers) as the frame it was taken left them.
  if (!ask->restored) CtScenePalSweepEntry(vm);
}
