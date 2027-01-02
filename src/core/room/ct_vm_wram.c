// ct_vm_wram.c -- the WRAM image's life: cold init, the location load's clears, CT_WATCH, the CtWram API and the opened-door list, out of ct_vm.c (D8).
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>   // offsetof: the CtWram layout assert
#include <stdlib.h>
#include <math.h>
#include "ct_vm.h"
#include "field_vm.h"
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "tables/ct_regroup.h"          // baked ROM battle-RETURN regroup script templates (tools/_gen_regroup.py)
#define CTPI 3.14159265358979323846
#include "ct_vm_priv.h"
#include "ct_vm_wram.h"
#include "bank7f_ram.h"
#include "world_ram.h"
#include "lz.h"

// The map's places as the load that unpacks it has them (lz.h): the same as the room reads them by.
typedef char lzMapPlaces[CT_LZ_MAP_IMAGE == FR_MAP_IMAGE && CT_LZ_BG1_CELLS == FR_MAP_BG1_CELLS && CT_LZ_BG2_CELLS == FR_MAP_BG2_CELLS
  && CT_LZ_BG3_CELLS == FR_MAP_BG3_CELLS && CT_LZ_PROP0 == FR_TILE_PROP0 && CT_LZ_PROP1 == FR_TILE_PROP1
  && CT_LZ_PROP2 == FR_TILE_PROP2 && CT_LZ_BG3_TILESET == B7_IMAGE(B7_BG3_TILESET) ? 1 : -1];

// Cold init, the port's C0/000E (reset; in the ROM also the in-game load-game path, wram_lifetime.md sec. 3,
// not ported). The only place the WRAM is zeroed; a location change must not come through here.
void memBoot(Mem* m) {
  memset(m, 0, sizeof *m);
  // Not derived: port seeds for $0104/$1BA7/$1BA8/$1BAA. The load never writes $0104/$1BA8/$1BAA ($1BA7 is
  // cleared by the init runner's 16-bit `58F0 STZ $1B80,X`), so these belong to cold init or to nothing.
  // $1BAB is not seeded: it is zero on the oracle (wram_load_census.md). The three $1BAx bytes set no story flag: they are
  // the worlds' copies, which every world's load writes over from the story itself (world_load.c).
  m->s[MR_FIELD_LEAD_FACING] |= 192; m->s[WR_STORY_FLAGS] |= 14; m->s[WR_STORY_01F3] |= 4; m->s[WR_STORY_01F1] |= 16;
  // New-game party: Crono only; the other active slots and the six reserve slots empty (0x80). Cold init,
  // because the location load never writes $2980-$2988; the Form screen's roster builder (C2/CD2B) reads them.
  m->s[BR_PARTY_CHAR_ID] = 0x00; m->s[BR_PARTY_CHAR_ID + 1] = 0x80; m->s[BR_PARTY_CHAR_ID + 2] = 0x80;
  for (int rsv = 3; rsv < 9; rsv++) m->s[BR_PARTY_CHAR_ID + rsv] = 0x80;
}

// What a location load clears: four DMA channel 7 zero fills set up by C0/2DF1 ($7E:1D00-1DFF, $7F:0200-03FF,
// $7E:1900-19FF, $7F:0580-1B3F); everything else in $7E survives (disasm/notes/wram_load_census.md sec. 1).
// C0/0B86-0C75: the location load's constant-init pass over the direct page (D = $0100) and a few absolutes (sec. 8).
static void memLoadInit0B86(Mem* m) {
  uint8_t* s = m->s;
  s[FV_RELOAD_LOCATION] = s[MR_FIELD_LOCATION]; s[FV_RELOAD_LOCATION + 1] = s[MR_FIELD_LOCATION + 1];      // 0B86 LDX $00  / 0B88 STX $0A   (16-bit)
  s[FV_RELOAD_TILE_X] = s[MR_FIELD_LEAD_TILE_X]; s[FV_RELOAD_TILE_Y] = s[MR_FIELD_LEAD_TILE_Y];      // 0B8A LDX $02  / 0B8C STX $0C
  s[FV_RELOAD_FACING] = s[MR_FIELD_LEAD_FACING];                             // 0B8E LDA $04  / 0B90 STA $0E
  s[FR_MENU_REFUSED] = 0; s[FR_PAUSE_REFUSED] = 0;   // 0B92 / 0B94
  s[FR_TRANSFER_REQ] = 0; s[FR_ACK_FADE_FLAGS] = 0;                      // 0B96 / 0B98  <- the op-0xE0 pending-change latch
  s[FV_CAMERA_ALIGN_BUSY] = 0; s[FR_IRQ_SERVICE_OFF] = 0;                      // 0B9A / 0B9C
  s[FR_COLDATA_SHADOW] = 0xE0;                                  // 0B9E LDA #E0 / 0BA0 STA $21
  s[FR_INIDISP_SHADOW] = 0; s[FV_AUTO_SCROLL_ON] = 0;                      // 0BA2 / 0BA4
  s[FR_CGWSEL_SHADOW] = 0x02;                                  // 0BA6 LDA #02 / 0BA8 STA $0BDE  (absolute, DB=$7E)
  s[FR_OAM_GROUP_B_END_MARK] = 0x00; s[FR_OAM_GROUP_B_END_MARK + 1] = 0x09;                // 0BAB LDX #0900 / 0BAE STX $7D
  s[FR_OAM_GROUP_C_END_MARK] = 0x70; s[FR_OAM_GROUP_C_END_MARK + 1] = 0x07;                // 0BB0 LDX #0770 / 0BB3 STX $7F
  s[FR_OAM_MAIN_END_MARK] = 0xA0; s[FR_OAM_MAIN_END_MARK + 1] = 0x08;                // 0BB5 LDX #08A0 / 0BB8 STX $7B
  s[FV_GFX_PACKET_TABLE_BANK] = s[FV_FRAME_RECORD_TABLE_BANK] = s[FV_SEQ_BASE_TABLE_BANK] = s[FV_SPEED_TABLE_BANK] = 0xE4;   // 0BBA LDA #E4 / 0BBC..0BC2 the four pointer banks
  s[FR_PLAYER_CONTROL] = 1; s[FR_LEAD_COLLISION_ON] = 1;                      // 0BC4 LDA #01 / 0BC6 / 0BC8
  s[FV_RUNNER_OP_BUDGET] = 0x05;                                  // 0BCA LDA #05 / 0BCC STA $68
  s[FR_HDMAEN_SHADOW] = 0x5F;                                  // 0BCE LDA #5F / 0BD0 STA $28
  s[FR_HDMA_BUILD_FLAGS] = 0; s[MR_FIELD_TEXTBOX_SIDE] = 0; s[MR_FIELD_TEXTBOX_STATE] = 0;       // 0BD2 / 0BD4 / 0BD6
  s[FR_TEXTBOX_SPEAKER_OBJ_HI] = 0; s[FV_STRING_TABLE_PTR + 2] = 0; s[FR_TEXTBOX_POS_REQ] = 0;       // 0BD8 / 0BDA / 0BDC
  s[FV_TILE_COPY_PLANE_MASK] = 0; s[FV_TILE_COPY_STYLE] = 0; s[FR_NMI_TILEMAP_JOB] = 0;       // 0BDE / 0BE0 / 0BE2
  s[FR_IRQ_MAP_JOBS] = 0; s[FV_JOINER_ANIMATES_FIRST] = 0; s[FR_NO_BG3_TILESET] = 0;       // 0BE4 / 0BE6 / 0BE8
  s[FR_DECISION_STATE] = 0;                                     // 0BEA STZ $62   <- the d-pad gate
  s[FR_DECISION_CURSOR_LINE] = 0x80;                                  // 0BEC LDA #80 / 0BEE STA $63
  s[FR_WINDOW_FX_STATE] = 0; s[FR_SCRIPT_REQUEST_FLAGS] = 0;                      // 0BF0 / 0BF2
  // 0BF4 REP #20: up to 0C1C every STZ is 16-bit and clears a pair.
  s[FV_STRING_TABLE_PTR] = 0; s[FV_STRING_TABLE_PTR + 1] = 0;                      // 0BF6 STZ $2B
  // 0BF8-0C0E: four 24-bit pointers, the words from ROM $E4:FFE0/E2/E4/E6 (baked; the VM reads no ROM)
  // beside the $E4 bank bytes stored above.
  { static const uint16_t p[4] = { 0x2000, 0x2300, 0x2600, 0x2800 };   // rom16($E4:FFE0 + 2n)
    static const int dst[4] = { 0x01AF, 0x01B2, 0x01B5, 0x01B8 };
    for (int i = 0; i < 4; i++) { s[dst[i]] = (uint8_t)p[i]; s[dst[i] + 1] = (uint8_t)(p[i] >> 8); } }
  s[FV_PAD_DECODED_EDGE_LATCH] = 0; s[FV_PAD_RAW_EDGE_LATCH] = 0;                      // 0C10 STZ $0150 (absolute, 16-bit)
  s[BR_CGRAM_BASE] = 0; s[BR_CGRAM_BASE + 1] = 0;                      // 0C13 LDA #0000 / 0C16 STA $7E2000
  s[BR_FIELD_IDLE_COUNTER] = 0; s[BR_FIELD_IDLE_COUNTER + 1] = 0;                      // 0C1A STZ $58
  // 0C1C SEP #20: 8-bit again.
  s[FV_PARTY_LEAD] = s[FV_PARTY_MEMBER2] = s[FV_PARTY_MEMBER3] = 0x80;          // 0C1E LDA #80 / 0C20 / 0C22 / 0C24
  s[FV_PC_OBJECT] = s[FV_PC_OBJECT + 1] = s[FV_PC_OBJECT + 2] = 0x80;          // 0C26 / 0C28 / 0C2A
  s[FV_PC_OBJECT + 4] = s[FV_PC_OBJECT + 3] = s[FV_PC_OBJECT + 5] = s[FV_PC_OBJECT + 6] = 0x80;   // 0C2C / 0C2E / 0C30 / 0C32
  s[MR_FIELD_PARTY_SHADOW] = s[BR_PARTY_CHAR_ID]; s[MR_FIELD_PARTY_SHADOW + 1] = s[BR_PARTY_CHAR_ID + 1]; s[MR_FIELD_PARTY_SHADOW + 2] = s[BR_PARTY_CHAR_ID + 2];   // 0C34-0C44: the active party
  // (read, never written; wram_lifetime.md sec. 4).
  s[FV_TOUCH_LATCH] = s[FV_BIG_SPRITE_OBJ] = 0x80;                      // 0C46 LDA #80 / 0C48 / 0C4A
  s[FR_LEAD_PLANE] = 0x01;                                  // 0C4C LDA #01 / 0C4E STA $55
  s[FV_DOOR_SFX_ID] = 0x53; s[FV_CHEST_SFX_ID] = 0x65; s[FR_BATTLE_SONG_ID] = 0x45;   // 0C50-0C5A
  s[BR_BATTLE_FLAGS] = 0;                                     // 0C5C LDA #00 / 0C5E STA $7E2989
  s[FR_W12SEL_SHADOW] = s[FR_W34SEL_SHADOW] = s[FR_WOBJSEL_SHADOW] = s[FR_BG3_SIZE_REQUEST] = 0; // 0C62-0C6D
  s[FR_RANDOM_CURSOR] = s[FR_PLAY_CLOCK_FRAMES];                             // 0C70 LDA $0400 / 0C73 STA $F8
  // CT_F8TRACE: prints the $C0:FE00 random cursor's seed (from the play clock $0400) on each load.
  { static int tr = -1; if (tr < 0) tr = getenv("CT_F8TRACE") ? 1 : 0;
    if (tr) printf("f8seed: loc %03X C0/0C70 $01F8 = %02X\n", s[MR_FIELD_LOCATION] | (s[MR_FIELD_LOCATION + 1] << 8), s[FR_RANDOM_CURSOR]); }
}

void memLocationLoad(Mem* m) {
  memset(m->s + MR_FIELD_WINDOW_PAGE, 0, 0x100);                   // C0/7F95
  memset(m->l, 0, 0x200);                            // C0/5717 -- $7F:0200-03FF
  memset(m->s + FV_OBJ_VEL_X, 0, 0x100);                   // C0/58B9
  // C0/58CA clears $7F:0580-1B3F: the per-object textbox latch $7F:0A00,X (C0/3580/3588/3635; op 0xBB takes
  // its completion arm when it is set, so a stale latch would swallow a scene's first box), the op-0xAD wait
  // counter $7F:0A01,X (C0/2F96), the CALL wait flag $7F:0980,X, the op-result page $7F:0A80,X, the
  // $7F:0B00,X move lifecycle and the party velocity ring $7F:0C00-0F7F.
  memset(m->hi + (B7_LOAD_CLEARED - 0x0400), 0, B7_LOAD_CLEARED_END - B7_LOAD_CLEARED);   // C0/58CA
  // C0/58CD `LDA #80 / STA $74..$77` (D = $0100): both queues empty -- the runner's ($0174/$0175, C0/59D9-5A46)
  // and the anim FIFO's head and tail ($0176/$0177; C0/C98A enqueues, C0/CA76 drains). A FIFO left non-empty
  // by the last location would link new objects behind entries the drain never reaches.
  m->s[FV_RUN_QUEUE_HEAD] = m->s[FV_RUN_QUEUE_TAIL] = m->s[FV_ANIM_QUEUE_HEAD] = m->s[FV_ANIM_QUEUE_TAIL] = 0x80;
  //
  // The load's own constant fills: $0920-092F = 0xFF (C0/5929), $0B80-0B87 = 0x80 (C0/7155).
  // The sprite heap's cursor: `58D7 LDX #8000 / 58DA STX $71` is direct page with D = $0100 (C0/58AA PLD), so the ROM
  // writes $7E:0171/0172, the bytes the object loaders read and advance (C0/456C LDA $71, C0/4631 / 4831; move.c
  // CtVmLoaderFamily). The port wrote $0071/$0072 until the live VM ran the graded loader body (F11, 2026-12-15).
  m->s[FV_SPRITE_HEAP_CURSOR] = 0x00; m->s[FV_SPRITE_HEAP_CURSOR + 1] = 0x80;            // C0/58D7 / 58DA
  memset(m->s + FV_GFX_SLOT_SPRITE_ID, 0xFF, 16);                    // C0/5929
  memset(m->s + FR_OBJPAL_SLOT_OWNER, 0x80, 8);                     // C0/7155
  memLoadInit0B86(m);                                // C0/0B86-0C75, the direct-page constant init
  // C0/56A6, the object init's head (C0/008E, every location load): `LDX #0048 / STX $69 / LDX #0078 / STX $6B /
  // STZ $09A0` (DP $0100) -- the two raster deadlines: the event runner's (C0/5A5D `CMP $69`) and the anim
  // drain's (C0/CA99 `CMP $6B`; op 0x47 moves it).
  m->s[FV_RUNNER_RASTER_DEADLINE] = 0x48; m->s[FV_RUNNER_RASTER_DEADLINE + 1] = 0x00;          // 56A6-56A9
  m->s[FV_DRAIN_RASTER_DEADLINE] = 0x78; m->s[FV_DRAIN_RASTER_DEADLINE + 1] = 0x00;          // 56AB-56AE
  m->s[FR_OBJ_UPLOAD_USED] = 0x00;                               // 56B0
  // C0/28AA resets the opened-door list (CtWramDoorListAppend's) to sixteen empty words ($7F:1CC8, 0x8080).
  // C0/0091 runs it after C0/56A6 on every field location load (not the overworld, C3 sequence, menu or
  // battle reload paths); nothing else touches the list before C0/2848, so running it here is equivalent.
  for (int k = 0; k < 0x20; k++) m->hi[B7_OPENED_DOORS - 0x0400 + k] = 0x80;
}

void memInit(Mem* m, const uint8_t* gmem) {
  memBoot(m);
  memLocationLoad(m);
  if (gmem) memcpy(m->g, gmem, 0x200);
}

#ifdef _WIN32
// ---- CT_WATCH: a write watch on one WRAM byte (hex offset into the flat image) ----
// The byte's page is read-only and a vectored exception handler single-steps each store, reporting the ones that change
// the byte (function, file:line, callers). Inert unless CT_WATCH is set; single-threaded. frame_wiring.md.
#include <windows.h>
#include <dbghelp.h>
#pragma comment(lib, "dbghelp.lib")
static uint8_t* gWatchAddr; static void* gWatchPage; static int gWatchArmed;
static uint8_t gWatchShadow; static void* gWatchPc;   // value across the single-step + the PC we stepped
static DWORD64 gWatchBt[16]; static int gWatchBtN;   // the faulting frame's callers (StackWalk64)
static void watchArm(void) {
  DWORD old;
  if (gWatchPage && VirtualProtect(gWatchPage, 4096, PAGE_READONLY, &old)) gWatchArmed = 1;
}
static LONG CALLBACK watchVeh(EXCEPTION_POINTERS* ep) {
  DWORD old;
  if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_ACCESS_VIOLATION && gWatchArmed) {
    uint8_t* hit = (uint8_t*)ep->ExceptionRecord->ExceptionInformation[1];
    if (hit >= (uint8_t*)gWatchPage && hit < (uint8_t*)gWatchPage + 4096) {
      // Note: do not filter on `hit == gWatchAddr`. A wide store (memset, a vectorised fill) faults at its
      // first address, not at the watched byte. Instead remember the value, step, and compare after.
      gWatchShadow = *gWatchAddr; gWatchPc = ep->ExceptionRecord->ExceptionAddress;
      // The faulting PC names memset for a CRT bulk store, so keep the callers too (walked on a copy of
      // ContextRecord); they are resolved only if the byte really changed.
      { CONTEXT cc = *ep->ContextRecord; STACKFRAME64 sf; memset(&sf, 0, sizeof sf);
        sf.AddrPC.Offset = cc.Rip; sf.AddrPC.Mode = AddrModeFlat;
        sf.AddrFrame.Offset = cc.Rbp; sf.AddrFrame.Mode = AddrModeFlat;
        sf.AddrStack.Offset = cc.Rsp; sf.AddrStack.Mode = AddrModeFlat;
        gWatchBtN = 0;
        while (gWatchBtN < 16 &&
               StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), GetCurrentThread(), &sf, &cc,
                           NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL) && sf.AddrPC.Offset)
          gWatchBt[gWatchBtN++] = sf.AddrPC.Offset;
      }
      if (0) {
        void* pc = ep->ExceptionRecord->ExceptionAddress;
        char buf[sizeof(SYMBOL_INFO) + 256];
        SYMBOL_INFO* si = (SYMBOL_INFO*)buf; si->SizeOfStruct = sizeof(SYMBOL_INFO); si->MaxNameLen = 255;
        DWORD64 disp = 0;
        IMAGEHLP_LINE64 ln; DWORD ldisp = 0; ln.SizeOfStruct = sizeof ln;
        if (SymFromAddr(GetCurrentProcess(), (DWORD64)pc, &disp, si))
          fprintf(stderr, "[watch] WRITE to the watched byte from %s +0x%llx (pc %p)\n", si->Name, (unsigned long long)disp, pc);
        else fprintf(stderr, "[watch] WRITE to the watched byte at pc %p (no symbol)\n", pc);
        if (SymGetLineFromAddr64(GetCurrentProcess(), (DWORD64)pc, &ldisp, &ln))
          fprintf(stderr, "[watch]   %s:%lu\n", ln.FileName, (unsigned long)ln.LineNumber);
        fflush(stderr);
      }
      VirtualProtect(gWatchPage, 4096, PAGE_READWRITE, &old);   // let the store through...
      gWatchArmed = 0;
      ep->ContextRecord->EFlags |= 0x100;                        // ...then single-step and re-arm
      return EXCEPTION_CONTINUE_EXECUTION;
    }
  }
  if (ep->ExceptionRecord->ExceptionCode == EXCEPTION_SINGLE_STEP && !gWatchArmed && gWatchPage) {
    if (gWatchAddr && *gWatchAddr != gWatchShadow) {                 // the step changed our byte
      char buf[sizeof(SYMBOL_INFO) + 256];
      SYMBOL_INFO* si = (SYMBOL_INFO*)buf; si->SizeOfStruct = sizeof(SYMBOL_INFO); si->MaxNameLen = 255;
      DWORD64 disp = 0; IMAGEHLP_LINE64 ln; DWORD ldisp = 0; ln.SizeOfStruct = sizeof ln;
      if (SymFromAddr(GetCurrentProcess(), (DWORD64)gWatchPc, &disp, si))
        fprintf(stderr, "[watch] %02X -> %02X by %s +0x%llx\n", gWatchShadow, *gWatchAddr, si->Name, (unsigned long long)disp);
      else fprintf(stderr, "[watch] %02X -> %02X at pc %p\n", gWatchShadow, *gWatchAddr, gWatchPc);
      if (SymGetLineFromAddr64(GetCurrentProcess(), (DWORD64)gWatchPc, &ldisp, &ln))
        fprintf(stderr, "[watch]   %s:%lu\n", ln.FileName, (unsigned long)ln.LineNumber);
      fflush(stderr);
      for (int f = 0; f < gWatchBtN; f++) {                      // the callers, nearest first
        DWORD64 d2 = 0; DWORD l2 = 0; IMAGEHLP_LINE64 li; li.SizeOfStruct = sizeof li;
        if (SymFromAddr(GetCurrentProcess(), gWatchBt[f], &d2, si)) {
          if (SymGetLineFromAddr64(GetCurrentProcess(), gWatchBt[f], &l2, &li))
            fprintf(stderr, "[watch]     #%d %s  (%s:%lu)\n", f, si->Name, li.FileName, (unsigned long)li.LineNumber);
          else fprintf(stderr, "[watch]     #%d %s +0x%llx\n", f, si->Name, (unsigned long long)d2);
        } else fprintf(stderr, "[watch]     #%d %llx\n", f, (unsigned long long)gWatchBt[f]);
      }
      fflush(stderr);
    }
    watchArm();
    return EXCEPTION_CONTINUE_EXECUTION;
  }
  return EXCEPTION_CONTINUE_SEARCH;
}
// CT_CRASHTRACE=1: an access violation anywhere prints the faulting function and its callers (file:line) to stderr,
// then the crash goes on as usual -- the port's own stack, for a crash with no debugger at hand.
static LONG CALLBACK crashVeh(EXCEPTION_POINTERS* ep) {
  if (ep->ExceptionRecord->ExceptionCode != EXCEPTION_ACCESS_VIOLATION || gWatchArmed) return EXCEPTION_CONTINUE_SEARCH;
  CONTEXT cc = *ep->ContextRecord; STACKFRAME64 sf; memset(&sf, 0, sizeof sf);
  sf.AddrPC.Offset = cc.Rip; sf.AddrPC.Mode = AddrModeFlat;
  sf.AddrFrame.Offset = cc.Rbp; sf.AddrFrame.Mode = AddrModeFlat;
  sf.AddrStack.Offset = cc.Rsp; sf.AddrStack.Mode = AddrModeFlat;
  fprintf(stderr, "[crash] access violation at %p (address %p)\n", ep->ExceptionRecord->ExceptionAddress,
          (void*)ep->ExceptionRecord->ExceptionInformation[1]);
  for (int f = 0; f < 16 && StackWalk64(IMAGE_FILE_MACHINE_AMD64, GetCurrentProcess(), GetCurrentThread(), &sf, &cc,
                                        NULL, SymFunctionTableAccess64, SymGetModuleBase64, NULL) && sf.AddrPC.Offset; f++) {
    char buf[sizeof(SYMBOL_INFO) + 256]; SYMBOL_INFO* si = (SYMBOL_INFO*)buf;
    si->SizeOfStruct = sizeof(SYMBOL_INFO); si->MaxNameLen = 255;
    DWORD64 d = 0; DWORD l = 0; IMAGEHLP_LINE64 li; li.SizeOfStruct = sizeof li;
    if (SymFromAddr(GetCurrentProcess(), sf.AddrPC.Offset, &d, si) && SymGetLineFromAddr64(GetCurrentProcess(), sf.AddrPC.Offset, &l, &li))
      fprintf(stderr, "[crash]   #%d %s  (%s:%lu)\n", f, si->Name, li.FileName, (unsigned long)li.LineNumber);
    else fprintf(stderr, "[crash]   #%d %llx\n", f, (unsigned long long)sf.AddrPC.Offset);
  }
  fflush(stderr);
  return EXCEPTION_CONTINUE_SEARCH;
}
static void watchStart(uint8_t* base) {
  if (getenv("CT_CRASHTRACE")) {
    static int on = 0;
    if (!on) { on = 1; SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS); SymInitialize(GetCurrentProcess(), NULL, TRUE);
               AddVectoredExceptionHandler(0, crashVeh); }
  }
  const char* e = getenv("CT_WATCH"); if (!e) return;
  unsigned off = (unsigned)strtoul(e, NULL, 16);
  SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_DEFERRED_LOADS);
  SymInitialize(GetCurrentProcess(), NULL, TRUE);
  gWatchAddr = base + off;
  gWatchPage = (void*)((uintptr_t)gWatchAddr & ~(uintptr_t)4095);
  AddVectoredExceptionHandler(1, watchVeh);
  watchArm();
  fprintf(stderr, "[watch] armed on %p (offset $%04X), page %p\n", (void*)gWatchAddr, off, gWatchPage);
}
#else
static void watchStart(uint8_t* base) { (void)base; }
#endif
CtWram* CtWramCreate(void) {
  // Page-aligned under the write watch so the protected page holds only the WRAM.
#ifdef _WIN32
  Mem* m = getenv("CT_WATCH") ? (Mem*)_aligned_malloc(sizeof *m, 4096) : (Mem*)malloc(sizeof *m);
#else
  Mem* m = (Mem*)malloc(sizeof *m);
#endif
  if (m) memBoot(m);
  if (m) watchStart((uint8_t*)m);
  return (CtWram*)m;
}
void     CtWramLocationLoad(CtWram* w) {
  if (!w) return;
  uint8_t before = ((Mem*)w)->s[FR_INIDISP_SHADOW];
  memLocationLoad((Mem*)w);
  if (getenv("CT_LOADCOST")) printf("locload: $0119 %02X -> %02X $011E=%02X (C0/0BA2)\n", before, ((Mem*)w)->s[FR_INIDISP_SHADOW], ((Mem*)w)->s[MR_FIELD_LOAD_RAMP_SKIP]);
}

uint8_t* CtWramSys(CtWram* w) { return w ? ((Mem*)w)->s : NULL; }
uint8_t* CtWramGlb(CtWram* w) { return w ? ((Mem*)w)->g : NULL; }
uint8_t gWmMask[WM_LEN];    // bits WE claim to own (w8 stores | shadow-diff changes)
int gWm = 0, gWmDropped = 0;


// C0/0C9D-0CBE: the commit half of the pending-location change: the location word -> $0105/6, the lead's tile X/Y and
// facing^1 -> $0107/8/9, then the staged $0112 -> $0100 and $0114 -> $0102 (16-bit), $0116 -> $0104 (8-bit). A WRAM
// operation, not a scene one: its two callers (the $0119 drain, a positional exit) need not have a live CtScene.
void CtWramCommitLocation(CtWram* w, int leadOff2) {
  Mem* m = (Mem*)w;
  if (!m) return;
  setRam8(m, WR_RETURN_LOCATION, ram8(m, MR_FIELD_LOCATION));  // 0C9D LDX $00 / 0C9F STX $05
  setRam8(m, WR_RETURN_LOCATION + 1, ram8(m, MR_FIELD_LOCATION + 1));
  setRam8(m, WR_RETURN_TILE_X, ram8(m, MR_FIELD_OBJ_X + 1 + leadOff2));  // 0CA3/0CA6  lead tile X
  setRam8(m, WR_RETURN_TILE_Y, ram8(m, MR_FIELD_OBJ_Y + 1 + leadOff2));  // 0CA8/0CAB  lead tile Y
  setRam8(m, WR_RETURN_FACING, ram8(m, FV_OBJ_FACING + leadOff2) ^ 1);  // 0CAD/0CB0 EOR #01 / 0CB2
  setRam8(m, MR_FIELD_LOCATION, ram8(m, FR_DEST_LOCATION));  // 0CB4 LDX $12 / 0CB6 STX $00
  setRam8(m, MR_FIELD_LOCATION + 1, ram8(m, FR_DEST_LOCATION + 1));
  setRam8(m, MR_FIELD_LEAD_TILE_X, ram8(m, FR_DEST_TILE_X));  // 0CB8 LDX $14 / 0CBA STX $02
  setRam8(m, MR_FIELD_LEAD_TILE_Y, ram8(m, FR_DEST_TILE_Y));
  setRam8(m, MR_FIELD_LEAD_FACING, ram8(m, FR_DEST_FACING));  // 0CBC LDA $16 / 0CBE STA $04  (8-bit)
}
// 16-bit WRAM words are little-endian, as the 65816 stores them.
// $1801,X / $1881,X: an object's tile, the high byte of its 16-bit position (1/16 px). The port's position is a double
// in pixels and does not wrap (only the WRAM image masks it), so the byte is taken from the masked value, as the ROM's
// readers find it. For a position on the map this is `(int)p >> 4`.
int vmTileByte(double p) { return (((int)floor(p * 16.0)) & 0xFFFF) >> 8; }

// ---- Opened-door list, $7F:1CC8 (disasm/notes/field_door_list.md) ----
// Sixteen 16-bit tile indices into the $7E:3000 map ((row << 8) | col, the door request's $015B), $8080 = empty, packed.
// C0/28AA resets it, C0/28C0 appends, C0/28E1 re-applies it after the map is decompressed afresh. `$7E3000,X` is
// long-indexed with a 16-bit X, so the address can run past $7EFFFF into bank $7F.
#define DOORLIST WRAM_AT(B7_IMAGE(B7_OPENED_DOORS))
static uint32_t doorCell(int x) { return WRAM_AT(FR_MAP_BG1_CELLS) + (uint32_t)(x & 0xFFFF); }
// C0/28C0, called from C0/0D49 with the tile index in $015B before the handler dispatch, so it runs for every door
// request whatever the tile holds. Already listed or list full: nothing (a seventeenth door is not remembered).
void CtWramDoorListAppend(CtWram* w, int tileIndex) {
  Mem* m = (Mem*)w;
  if (!m) return;
  tileIndex &= 0xFFFF;                                 // `CMP $5B` / `LDA $5B` are 16-bit (REP #20)
  for (int x = 0; x < 0x20; x += 2) {
    int v = r16(m, DOORLIST + (uint32_t)x);
    if (v & 0x8000) { w16(m, DOORLIST + (uint32_t)x, tileIndex); return; }   // 28C9 BMI -> 28D9
    if (v == tileIndex) return;                                              // 28CD BEQ -> 28D6
  }
}
// C0/28F9, one entry: the map byte at the listed tile selects an arm by its closed id, and each arm writes the
// block's open ids as constants (ARM below: offsets and values). Any other id -> 2918, nothing written.
// Returns 1 when an arm ran.
static int doorReapply(Mem* m, int x) {
  int id = r8(m, doorCell(x));                         // 28FA TAX / SEP #20 / 28FD LDA $7E3000,X
  static const struct { uint8_t id, n; int16_t d[6]; uint8_t v[6]; } ARM[5] = {
    { 0xE6, 2, { 0, -0x100 },                                  { 0xE7, 0xE7 } },                               // 291C
    { 0xEC, 4, { 0, 1, 1 - 0x100, -0x100 },                    { 0xED, 0xEF, 0xEB, 0xE9 } },                   // 2933
    { 0xEE, 4, { 0, -1, -1 - 0x100, -0x100 },                  { 0xEF, 0xED, 0xE9, 0xEB } },                   // 2958
    { 0xFA, 6, { 0, 1, 1 - 0x100, -0x100, -0x200, 1 - 0x200 }, { 0xFB, 0xFD, 0xF9, 0xF7, 0xF3, 0xF5 } },       // 297D
    { 0xFC, 6, { 0, -1, -1 - 0x100, -0x100, -0x200, -1 - 0x200 }, { 0xFD, 0xFB, 0xF7, 0xF9, 0xF5, 0xF3 } },    // 29BA
  };
  for (int k = 0; k < 5; k++) {
    if (ARM[k].id != id) continue;
    for (int u = 0; u < ARM[k].n; u++) w8(m, doorCell(x + ARM[k].d[u]), ARM[k].v[u]);   // X steps are 16-bit
    return 1;
  }
  return 0;                                            // 2918 REP #20 / PLX / RTS
}
// C0/28E1: re-applies each listed entry up to the first empty word. Returns the number of entries whose arm
// ran (a trace number, not a ROM value).
int CtWramDoorListApply(CtWram* w) {
  Mem* m = (Mem*)w;
  if (!m) return 0;
  int n = 0;
  for (int x = 0; x < 0x20; x += 2) {
    int v = r16(m, DOORLIST + (uint32_t)x);
    if (v & 0x8000) break;                             // 28EA BMI -> 28F6
    n += doorReapply(m, v);
  }
  return n;
}
// C0/0D4C: the five door handlers' $7E:3000 half. `0D4C LDX $5B / LDA $7E3000,X` dispatches on the metatile's value and
// each handler INCs a fixed block (H below), 8-bit except the E6 handler's second cell (0D7D-0D8E, a 16-bit INC of the
// word at (r-1,c)). Returns 1 when a handler ran, 0 for any other id (C0/0D75 BRL ->16DC); the host copies the bumped
// cells to the render's map.
int CtWramDoorOpen(CtWram* w, int tileIndex) {
  Mem* m = (Mem*)w;
  if (!m) return 0;
  int x = tileIndex & 0xFFFF, id = r8(m, doorCell(x));
  static const struct { uint8_t id, n; int16_t d[6]; } H[4] = {
    { 0xEC, 4, { 0, 1, 1 - 0x100, -0x100 } },                               // 0E5F
    { 0xEE, 4, { 0, -1, -1 - 0x100, -0x100 } },                             // 1014
    { 0xFA, 6, { 0, 1, 1 - 0x100, -0x100, -0x200, 1 - 0x200 } },            // 11C9
    { 0xFC, 6, { 0, -1, -1 - 0x100, -0x100, -0x200, -1 - 0x200 } },         // 1454
  };
  if (id == 0xE6) {                                    // 0D78 INC A / STA $7E3000,X
    w8(m, doorCell(x), id + 1);
    uint32_t a = doorCell(x - 0x100);                  // 0D7D-0D8A, sixteen bits wide
    w16(m, a, (r16(m, a) + 1) & 0xFFFF);
    return 1;
  }
  for (int k = 0; k < 4; k++) {
    if (H[k].id != id) continue;
    for (int u = 0; u < H[k].n; u++) { uint32_t a = doorCell(x + H[k].d[u]); w8(m, a, r8(m, a) + 1); }
    return 1;
  }
  return 0;
}

