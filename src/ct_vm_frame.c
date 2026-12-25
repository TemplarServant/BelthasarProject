// ct_vm_frame.c -- the frame's services around the tick: the box machine C0/1F87, the $0117 bit 5 copy service, C0/21E1's entry 0C, the exit commit, out of ct_vm.c (D8).
#include <stdio.h>
#include "romview.h"     // the ROM's small tables from ct_assets.dat (CT_ASSET_TABLE)
#include <stdlib.h>
#include <stdint.h>
#include <string.h>
#include <stddef.h>   // offsetof: the CtWram layout assert
#include <stdlib.h>
#include <math.h>
#include "move.h"
#include "seq_xlat.h"      // CtXlatWipeCall: the window wipe C3/01E4 translated
#include "ct_vm.h"
#include "field_vm.h"
#include "battle_ram.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "world_ram.h"
#include "bank7f_ram.h"
#include "ct_vm_mover.h"
#include "ct_vm_wram.h"
#include "ct_vm_objload.h"
#include "ct_vm_textbox.h"
#include "ct_vm_bridge.h"
#include "ct_vm_camera.h"
#include "ct_vm_follow.h"
#include "ct_vm_window.h"
#include "ct_vm_priv.h"   // Mem, its accessors, struct CtScene: shared by the ct_vm*.c files
#include "hdma_table.h"     // FD/C2C1, the field's HDMA table builder (CtHdmaTableBuild)
#include "rom_verify.h"
#include "objslot.h"       // FD/E39C, the palette-effect records op 0x88 arms (the battle's body)
#include "lz.h"
#include "field_cost.h"     // ct_vm_op_cycles: the load's object pass, op by op
#include "tables/ct_regroup.h"          // baked ROM battle-RETURN regroup script templates (tools/_gen_regroup.py)
#include "wipe.h"                     // CtWipeRoutine: the window wipe C3/01E4 and its seed C3/02DD, native
#define CTPI 3.14159265358979323846
#include "ct_vm_priv.h"
#include "ct_vm_frame.h"

// ---- Message box machine, C0/1F87 (dispatch on $0129; D = $0100; disasm/notes/textbox.md,
//      field_textbox_a_press.md). Not modelled here: the C2 text engine's buffers (the host's).
// (the field's window effects: the wipe, the iris, the colour-window and fixed circles, the quad window: ct_vm_window.c)

// C0/2126's head, 212E-216A: the code the last render stopped on ($0215) moves the line cursor $0131 before the next
// render. A page code (09-0C) restarts it (2161 `LDA #00`), a line code (05-08) steps it (215B `LDA $31 / CMP #03 /
// BNE -> INC A`, so line 3 wraps to 0); both `STZ $32` and clear the line buffer (JSR C0/20B2). Other codes leave it.
static void tbLineStep(Mem* m, int code) {
  if (code >= 0x09 && code <= 0x0C) setRam8(m, FR_TEXTBOX_LINE, 0);
  else if (code >= 0x05 && code <= 0x08) { int l = ram8(m, FR_TEXTBOX_LINE); setRam8(m, FR_TEXTBOX_LINE, (uint8_t)(l == 3 ? 0 : l + 1)); }
}
void CtSceneTextboxLineStep(CtScene* sc, int code) { if (sc) tbLineStep(sc->mem, code); }

// C0/2096 set $0129 = 6 this frame (a pause ran out); C0/2126 types from the next. One frame long, so kept out of
// CtScene (whose layout the CTFS snapshots carry).
int gTbResumeArmed = 0;
void tbMachineTick(CtScene* sc) {
  Mem* m = sc->mem;
  uint8_t st = (uint8_t)ram8(m, MR_FIELD_TEXTBOX_STATE);
  gTbResumeArmed = 0;
  if (st == 0) return;
  // $0131 is the line cursor. Its writers are these handlers (1FB9 STZ, 1FC2 INC, 1FEE STZ) and the typewriter's head
  // (tbLineStep: here at 1FC5's JSR C0/2126, the host's typewriter otherwise). $0136 is the NMI's upload request (C0/EB79
  // -> C0/6ECB copies the line buffer into window line $0131 while it is non-zero): 1FBB = 1, 1FF2 = 0 here, 21A3 = 1
  // in the host's typewriter, 21DC = $81 in CtSceneTextboxRevealDone, and the NMI's own EB7F STZ (field.c).
  if (st == 8 && sc->tbPageArmed) {
    // the host's press turned the page this frame: the ROM's 2086 `LDA #08 / STA $29 / RTL` ends the machine's frame,
    // so 1FB4 (the clear, $0131 = 0) belongs to the next frame.
    sc->tbPageArmed = 0;
  } else if (st == 1 || st == 8) {                            // 1FB4 (JSR C0/20B2: the line buffer is the host's)
    setRam8(m, MR_FIELD_TEXTBOX_STATE, (uint8_t)(st + 1));
    setRam8(m, FR_TEXTBOX_LINE, 0);                           // 1FB9 STZ $31
    setRam8(m, FR_TEXTBOX_UPLOAD_REQ, 1);                     // 1FBB LDA #01 / STA $36: the NMI uploads the blank lines
  } else if ((st >= 2 && st <= 4) || (st >= 9 && st <= 0xB)) {  // 1FC0
    setRam8(m, MR_FIELD_TEXTBOX_STATE, (uint8_t)(st + 1));
    setRam8(m, FR_TEXTBOX_LINE, (uint8_t)(ram8(m, FR_TEXTBOX_LINE) + 1));  // 1FC2 INC $31
  } else if (st == 0xC) {                                     // 1FC5
    setRam8(m, MR_FIELD_TEXTBOX_STATE, 6);
    tbLineStep(m, ram8(m, BR_MSG_ENGINE_ANSWER));             // 1FC9 JSR C0/2126: the page's own code
  } else if (st == 5) {                                       // 1FCD
    if (ram8(m, MR_FIELD_TEXTBOX_SIDE) == 0) {
      int req = ram8(m, FR_TEXTBOX_POS_REQ), pos;
      if (req == 1 || req == 2) pos = req;
      else pos = (ram8(m, FV_OBJ_SCREEN_Y + ram8(m, FR_TEXTBOX_SPEAKER_OBJ)) & 0x80) ? 1 : 2;  // 1FDD LDX $2E / LDA $0A80,X / BPL
      setRam8(m, MR_FIELD_TEXTBOX_SIDE, (uint8_t)pos);
      setRam8(m, MR_FIELD_TEXTBOX_HEIGHT, 0);
      setRam8(m, FR_TEXTBOX_LINE, 0);                         // 1FEE STZ $31
      w8(m, 0x7E0133, 0);                                     // 1FF0 STZ $33
      setRam8(m, FR_TEXTBOX_UPLOAD_REQ, 0);                   // 1FF2 STZ $36: no upload while the window opens
      // $0215 is seeded with the window (04), so a box does not inherit the previous box's 00 ("the string
      // is finished") during its ramp, which would arm a multi-page decision's cursor on the first page.
      // Afterwards it holds 0x10 while typing, each break code as consumed, and the code the string ended on.
      setRam8(m, BR_MSG_ENGINE_ANSWER, 0x04);
    } else {                                                  // 1FF8: the open ramp
      int c = ram8(m, MR_FIELD_TEXTBOX_HEIGHT), open = (c == 0x28);
      for (int k = 0; k < 4 && !open; k++) { c++; open = (c == 0x28); }
      setRam8(m, MR_FIELD_TEXTBOX_HEIGHT, (uint8_t)c);
      if (open) setRam8(m, MR_FIELD_TEXTBOX_STATE, 6);        // 2045
    }
  } else if (st == 7) {
    // C0/201C: state 7 branches on $0162 before the press latch $0134: 0 = the plain box; 1 arms the cursor ($0163 =
    // $0164, $0162 = 2) once no control code is pending in $0215; 3 = confirmed -> 2058 (close). textbox.md.
    int d = ram8(m, FR_DECISION_STATE);
    int t34 = ram8(m, FR_TEXTBOX_WAIT) | (ram8(m, FR_TEXTBOX_WAIT + 1) << 8);
    if (d == 0 && t34 != 0 && t34 != 0xFFFF) {
      // 20A9 `CPX #FFFF / BEQ` / 20AE `DEX / STX $34`: the pause's count. An in-string `03 n` left $0134 = n * 15 (C0/21A8,
      // CtSceneTextboxPause) and only this frame tick spends it; A does not (C0/1AB8 spends FFFF only).
      t34--;
      setRam8(m, FR_TEXTBOX_WAIT, (uint8_t)t34); setRam8(m, FR_TEXTBOX_WAIT + 1, (uint8_t)(t34 >> 8));
    } else if (d == 0 && t34 == 0 && ram8(m, BR_MSG_ENGINE_ANSWER) == 0x03) {
      // 2058 on the pause code: 2096 `LDA $0216 / BEQ ->2081`. A pause that ran out types on (`LDA #06 / STA $29`), and
      // `03 00` (no count) closes the box with no press (2081 `LDA #0D / STA $29`).
      if (ram8(m, FR_TEXT_PAUSE_COUNT)) { setRam8(m, MR_FIELD_TEXTBOX_STATE, 6); gTbResumeArmed = 1; }  // 209B ... RTL: the typewriter is next frame's
      else setRam8(m, MR_FIELD_TEXTBOX_STATE, 0x0D);
    } else if (d == 0 && t34 == 0) {
      // 20A5 `LDX $34 / BEQ ->2058`: advance now, no press. The typewriter reached state 7 through 21D8 alone (a
      // self-turning page code, 0x09/0x0A), which leaves $0134 at 0. 2058 on the code: a page code -> 2086
      // `LDA #08 / STA $29`; a line code -> 8 when the window is full ($0131 == 3), else back to 6. (A pressed box
      // never gets here with $0134 == 0: the host's press turns the page or closes it in the same frame.)
      int c = ram8(m, BR_MSG_ENGINE_ANSWER);
      if ((c >= 0x09 && c <= 0x0C) || (c >= 0x05 && c <= 0x08 && ram8(m, FR_TEXTBOX_LINE) == 3)) setRam8(m, MR_FIELD_TEXTBOX_STATE, 8);
      else if (c >= 0x05 && c <= 0x08) setRam8(m, MR_FIELD_TEXTBOX_STATE, 6);
    } else if (d == 1) {
      if (ram8(m, BR_MSG_ENGINE_ANSWER) == 0) {                 // 2024/2027: the last page
        setRam8(m, FR_DECISION_CURSOR_LINE, (uint8_t)ram8(m, FR_DECISION_FIRST_LINE));  // 2029-202B
        setRam8(m, FR_DECISION_STATE, 2);                       // 202D-202F
      }
    } else if (d == 3) {                                        // 20A0 -> 2058 -> 2081
      setRam8(m, MR_FIELD_TEXTBOX_STATE, 0x0D);
    }
    /* d == 0: the host's plain-box press path owns it. d == 2: 20A4 RTL, nothing. */
  } else if (st == 0x0D && !sc->tbCloseArmed) {              // 2032
    int c = ram8(m, MR_FIELD_TEXTBOX_HEIGHT), done = 0;
    if (c == 0) done = 1;
    else if (!--c) done = 1;
    else if (!--c) done = 1;
    else if (!--c) done = 1;
    else --c;                                    /* the 4th DEC is not tested */
    setRam8(m, MR_FIELD_TEXTBOX_HEIGHT, (uint8_t)c);
    if (done) {                                                // 204D / 204F / 2051
      setRam8(m, MR_FIELD_TEXTBOX_STATE, 0); setRam8(m, MR_FIELD_TEXTBOX_SIDE, 0);
      setRam8(m, FR_SCRIPT_REQUEST_FLAGS, (uint8_t)(ram8(m, FR_SCRIPT_REQUEST_FLAGS) & ~0x20));
    }
  }
  if (st != 0x0D) sc->tbCloseArmed = 0;                       // the arm frame passes; the ramp starts next tick
  else if (sc->tbCloseArmed) sc->tbCloseArmed = 0;
}

// FD/FFF7 -> FD/E39C, one frame of the twelve palette-effect records (src/objslot.c). Reached from C0/00BF's slot
// (C0/00CD), from C0/00DE (the style branch's frames) and from C0/1793 after the queued copy.
int gObjSlotCalls = 0;
void ctObjSlotFrame(CtScene* sc) {
  static int tr = -1;
  if (tr < 0) tr = getenv("CT_OBJSLOTTRACE") ? 1 : 0;
  CtObjSlotIo io = { sc->mem->s, NULL, NULL, tr ? "objslot" : NULL, gObjSlotCalls++, 1, gRomImg, (long)gRomImgLen };
  CtObjSlotService(&io);
}

// C0/00EB, one wait of the field's return from a battle: `JSR C0/881E / JSR C0/00DE / BRL C0/EC60`, i.e. the
// camera tail, then C0/00DE (`JSL FD/C2C1`, which builds a HDMA table set and flips $0153 bit 0, and `JSL FD/FFF7`
// -> FD/E39C), then the NMI wait. C0/0304 makes four of them and C0/18C1's tail a fifth (field.c); each is one
// frame of the return, the first on the ack's own frame.
void CtSceneReturnWaitFrame(CtScene* sc) {
  if (!sc) return;
  CtSceneCameraTick(sc);                              // C0/881E (the lead's controls are the host's; the camera is this layer's)
  CtHdmaTableBuild(sc->mem->s);                       // C0/00DE: JSL FD/C2C1
  ctObjSlotFrame(sc);                                 //          JSL FD/FFF7 -> FD/E39C
}
// C0/02AF-02C1, one frame of the defeat's fade: `JSR C0/881E / JSL FD/FFF7 / JSR C0/EC60`, the camera and FD/E39C, no
// C0/00DE (the wait before it, C0/02A0-02AD, is C0/00EB itself: CtSceneReturnWaitFrame).
void CtSceneDefeatFadeFrame(CtScene* sc) {
  if (!sc) return;
  CtSceneCameraTick(sc);                              // C0/02B9 JSR C0/881E
  ctObjSlotFrame(sc);                                 // C0/02BC JSL FD/FFF7 -> FD/E39C
}

// ---- The $0117 bit 5 service, C0/1770-188B (disasm/notes/field_tile_copy_e5.md) ----
// C0/0C76's dispatch reaches C0/1770 after bits 7 / 6 / 4 / 1: the camera aligns (C0/885A, a whole event frame per
// step), then the copy (C0/AF4E) on op 0xE5's operands, then the style branch C0/179A.
int CtSceneXferFrame(const CtScene* sc) {
  if (!sc || sc->loadFadeIn) return CT_XF_NORMAL;    // C0/2848's ramp is not the main loop: no dispatch there
  if (sc->xfer == 2) return CT_XF_STYLE;
  if (sc->xfer == 3) return CT_XF_RESUME;
  if (sc->xfer == 1) return CT_XF_ALIGN;
  const uint8_t* s = sc->mem->s;
  if ((s[FR_TRANSFER_REQ] & 0x20) && !(s[FR_TRANSFER_REQ] & 0xC0)) return CT_XF_ENTER;   // 0C8F BPL / 0CC7 BIT #40 are dispatched first
  if (s[FV_CAMERA_ALIGN_BUSY]) return CT_XF_ALIGN;                 // a seed taken inside C0/1781-178E (C0/1770 is $0138's only armer)
  return CT_XF_NORMAL;
}

// C0/179A's styles, on $0145 = the low three bits of op 0xE5's mask (which of BG1/BG2/BG3 the copy touched): the
// frames each spends (17A0 / 17C9 / 17F5 / 1866; every one ends in C0/EC60) and the one whose NMI upload (C0/EAD1,
// $46) puts the new tiles on screen. field_tile_copy_e5.md.
static const int kXferStyleFrames[8] = { 0, 2, 2, 4, 2, 0, 0, 0 };
static const int kXferStyleShown[8]  = { 0, 1, 1, 2, 1, 0, 0, 0 };

// C0/74D4 / 74E8 / 74F7: a layer's re-origin after its tilemap is rebuilt at the camera: STZ its tilemap origin ($1D99 /
// $1D9B / $1D9D) and its two HDMA step counters ($1D87,$1D89 / $1D8B,$1D8D / $1D8F,$1D91), all sixteen-bit, then C0/7F9A
// (the edge-upload addresses $1D9F-$1DAB, render-side). The port's picture keeps each layer's build origin as an offset
// from BG1's (bgD2*/bgD3*, CtSceneLayerOffsets): BG1 re-origined moves BG1's, BG2/BG3 re-origined sit on BG1's camera.
void ctXferReorigin(CtScene* sc, int layer) {
  uint8_t* s = sc->mem->s;
  int b1x = (int16_t)(s[BR_FIELD_SCROLL_COUNTERS] | (s[BR_FIELD_SCROLL_COUNTERS + 1] << 8)), b1y = (int16_t)(s[BR_FIELD_SCROLL_COUNTERS + 2] | (s[BR_FIELD_SCROLL_COUNTERS + 3] << 8));
  if (layer == 0) { sc->bgD2x -= b1x; sc->bgD2y -= b1y; sc->bgD3x -= b1x; sc->bgD3y -= b1y; }
  else if (layer == 1) { sc->bgD2x = b1x; sc->bgD2y = b1y; }
  else { sc->bgD3x = b1x; sc->bgD3y = b1y; }
  static const int org[3] = { FR_TILEMAP_ORIGIN, FR_TILEMAP_ORIGIN + 2, FR_TILEMAP_ORIGIN + 4 };
  static const int ctr[3] = { BR_FIELD_SCROLL_COUNTERS, BR_FIELD_SCROLL_COUNTERS + 4, BR_FIELD_SCROLL_COUNTERS + 8 };
  s[org[layer]] = s[org[layer] + 1] = 0;
  for (int k = 0; k < 4; k++) s[ctr[layer] + k] = 0;
  CtVmBgAddr7F9A(s);                                  // 74E3 JSR C0/7F9A
}
// A style frame's tilemap: C0/75E9 / 78EC / 7CB5 build the layer into $7E:C800 at the camera (move.c CtVmBgBuildLayer)
// and the NMI's $46 arm DMAs $0800 bytes of it to the word the arm names (C0/EADC `LDX $1D7C` / EAFC `$1D7E` / EB1C
// `$1D82` / EB33 `$1D80`, each `JSR C0/7F62`) -- one half, whatever the layer. The DMA is done here, with the buffer as
// this frame built it and the word as the NMI will find it.
void ctXferBuild(uint8_t* s, int layer) { CtVmBgBuildLayer(s, layer); }
void ctXferUpload(const uint8_t* s, int wordAt) {
  CtVmBgTilemapDma(s, s[wordAt] | (s[wordAt + 1] << 8), 0x800);
}

static void ctXferSwapBg1(uint8_t* s) {               // 180E-1822 / 1835-184B: LDX $7C / PHX / LDX $82 / STX $7C / PLX / STX $82
  uint8_t a = s[FR_TILEMAP_VRAM_ADDR], b = s[FR_TILEMAP_VRAM_ADDR + 1];
  s[FR_TILEMAP_VRAM_ADDR] = s[FR_TILEMAP_VRAM_BACK]; s[FR_TILEMAP_VRAM_ADDR + 1] = s[FR_TILEMAP_VRAM_BACK + 1]; s[FR_TILEMAP_VRAM_BACK] = a; s[FR_TILEMAP_VRAM_BACK + 1] = b;
}

// ---- C0/21E1's entry 0C (C0/264F): the warp circle `FF 9E` waits for ----
// The main loop is inside it for 106 frames: each is `JSR C0/00DE` and `JSR C0/EC60` only. gE0CWait = the wait the
// CPU stands in (0 none; 1 = 2688, 2 = 268E, 3 = 26C4, 4 = 26D7, 5 = 26EE, 6 = 2722); not in CtScene, so a
// savestate's layout stays. Listing and measurements: field_iris_window.md. The picture's live bytes: CtVmHdmaAhead.
void ctObjSlotFrame(CtScene* sc);
void ctXferReorigin(CtScene* sc, int layer);
void ctXferBuild(uint8_t* s, int layer);
void ctXferUpload(const uint8_t* s, int wordAt);
static void ctE0C00DE(CtScene* sc) {                                                       // C0/00DE
  if (gAheadSpec) return;          // (the look-ahead's copy: FD/C2C1 and FD/E39C write no byte it reads; their statics stay)
  CtHdmaTableBuild(sc->mem->s); ctObjSlotFrame(sc);
}
static void ctE0CCircle(Mem* m) {                                                          // C0/2725
  setRam8(m, WR_CIRCLE_RADIUS, ram8(m, FR_IRIS_RADIUS));
  uint16_t buf = ram8(m, FR_HDMA_BUILD_FLAGS) ? 0x17C8 : 0x1AC8;             // 272A LDA $53 / BEQ
  setRam16(m, WR_CIRCLE_LINES_PTR, buf); setRam8(m, WR_CIRCLE_LINES_PTR + 2, 0x7F);
  ctCircleBuild(m, 0x80);                                                    // 2746 LDA #80 / JSL C3/0008
}
static int ctE0CDec(Mem* m) {                                                // DEC $1DFF / BNE: 1 = the loop goes on
  uint8_t v = (uint8_t)(ram8(m, FR_CIRCLE_WARP_FRAMES) - 1);
  setRam8(m, FR_CIRCLE_WARP_FRAMES, v);
  return v != 0;
}
// 264F-2688: the entry's own frame (the main loop's head ran before it, C0/00B1).
void ctEntry0CBegin(CtScene* sc) {
  Mem* m = sc->mem; uint8_t* s = m->s;
  if (!gAheadSpec) {               // (the look-ahead's copy: the builds write no byte it reads, and the NMI's upload is not the pass)
    ctXferBuild(s, 0);                                                       // 2658 JSR C0/75E9 (D = $1D00)
    ctXferReorigin(sc, 1);                                                   // 265C JSR C0/74E8
    ctXferReorigin(sc, 2);                                                   // 265F JSR C0/74F7
  }
  ctE0C00DE(sc);                                                             // 2662
  setRam8(m, FR_NMI_TILEMAP_JOB, 0x02);                                      // 2665
  setRam8(m, B7_IMAGE(B7_FIELD_HDMA_TM), 0x13); setRam8(m, FV_TMW_SHADOW, 0x11); setRam8(m, FR_BG2_WAVE_ON, 0x11);  // 2669-2675
  setRam8(m, B7_IMAGE(B7_FIELD_HDMA_BGSC) + 1, ram8(m, FR_TILEMAP_VRAM_ADDR + 3));  // 2678-267F
  setRam8(m, FV_TSW_SHADOW, ram8(m, FR_TILEMAP_VRAM_ADDR + 3));
  setRam8(m, FR_CIRCLE_WARP_FRAMES, 0x20);                                   // 2683
  gE0CWait = 1;
  if (gAheadSpec) return;          // (the pass ends in 2688's wait: what its NMI does below is not the pass's)
  // 2688 JSR C0/EC60: this wait's NMI takes `$46` = 02 -- EAFC `LDX $1D7E / STX $48 / JSR C0/7F62` ($0800 bytes of the
  // buffer to BG2's word), `STZ $46` (the next tick's, xferNmi46), EB06 `LDA $1D7D / ORA #01 / STA $7F14F0`.
  ctXferUpload(s, FR_TILEMAP_VRAM_ADDR + 2);
  setRam8(m, B7_IMAGE(B7_FIELD_HDMA_BGSC), (uint8_t)(ram8(m, FR_TILEMAP_VRAM_ADDR + 1) | 0x01));
  sc->xferNmi46 = 1;
}
// One frame inside the routine, from the wait the CPU stood in to the next one. Returns 1 when 2722's wait has ended
// (the `RTS` into C0/00B4: the iteration goes on from C0/274D).
int ctEntry0CFrame(CtScene* sc) {
  Mem* m = sc->mem;
  switch (gE0CWait) {
  case 1: goto L268B;
  case 2:
    if (ctE0CDec(m)) goto L268B;                                             // 2691 DEC $1DFF / BNE ->268B
    setRam8(m, FR_W12SEL_SHADOW, 0x22); setRam8(m, FR_W34SEL_SHADOW, 0x00); setRam8(m, FR_WOBJSEL_SHADOW, 0x00);  // 2696-26A0
    setRam8(m, WR_CIRCLE_X, 0x78); setRam8(m, WR_CIRCLE_Y, 0x20);            // 26A3-26AA
    setRam8(m, FR_IRIS_RADIUS, 0x01);                                        // 26AD
    setRam8(m, FR_HDMAEN_SHADOW, (uint8_t)(ram8(m, FR_HDMAEN_SHADOW) | 0x20));  // 26B1 TSB $28
    setRam8(m, FR_CIRCLE_WARP_FRAMES, 0x14);                                 // 26B5
    goto L26BA;
  case 3:
    if (ctE0CDec(m)) goto L26BA;                                             // 26C7 / 26CA
    setRam8(m, FR_CIRCLE_WARP_FRAMES, 0x20);                                 // 26CC
    goto L26D1;
  case 4:
    if (ctE0CDec(m)) goto L26D1;                                             // 26DA / 26DD
    setRam8(m, FR_CIRCLE_WARP_FRAMES, 0x14);                                 // 26DF
    goto L26E4;
  case 5:
    if (ctE0CDec(m)) goto L26E4;                                             // 26F1 / 26F4
    setRam8(m, FR_WINDOW_FX_STATE, 0x0D);                                    // 26F6
    setRam8(m, FR_BG2_WAVE_ON, 0x00); setRam8(m, FV_TMW_SHADOW, 0x00); setRam8(m, FV_TSW_SHADOW, 0x00);  // 26FA-2704
    setRam8(m, FR_W12SEL_SHADOW, 0x00); setRam8(m, FR_W34SEL_SHADOW, 0x00); setRam8(m, FR_WOBJSEL_SHADOW, 0x00);  // 2708-270E
    setRam8(m, FR_HDMAEN_SHADOW, (uint8_t)(ram8(m, FR_HDMAEN_SHADOW) & ~0x20));  // 2711 TRB $28
    setRam8(m, B7_IMAGE(B7_FIELD_HDMA_BGSC) + 1, (uint8_t)(ram8(m, FR_TILEMAP_VRAM_ADDR + 3) | ram8(m, FR_TILEMAP_SIZE_BITS + 1)));  // 2715-271B
    ctE0C00DE(sc);                                                           // 271F
    gE0CWait = 6; return 0;                                                  // 2722 BRL C0/EC60
  default:
    gE0CWait = 0; return 1;                                                  // EC60's RTS: back in the main loop
  }
L268B:
  ctE0C00DE(sc);
  gE0CWait = 2; return 0;                                                    // 268E
L26BA:
  ctE0CCircle(m);
  setRam8(m, FR_IRIS_RADIUS, (uint8_t)(ram8(m, FR_IRIS_RADIUS) + 2));        // 26BD INC $3C / INC $3C
  ctE0C00DE(sc);
  gE0CWait = 3; return 0;                                                    // 26C4
L26D1:
  ctE0CCircle(m);
  ctE0C00DE(sc);
  gE0CWait = 4; return 0;                                                    // 26D7
L26E4:
  ctE0CCircle(m);
  setRam8(m, FR_IRIS_RADIUS, (uint8_t)(ram8(m, FR_IRIS_RADIUS) - 2));        // 26E7 DEC $3C / DEC $3C
  ctE0C00DE(sc);
  gE0CWait = 5; return 0;                                                    // 26EE
}
// The main loop is inside C0/264F this frame (asked before the tick, as CtSceneMainLoopParked): every such frame ends in
// C0/EC60, unlike a sound upload's.
int CtSceneEntry0CHold(const CtScene* sc) { return sc && gE0CWait != 0; }

// The NMI of a style frame that hands a tilemap: C0/EAD1 `LDA $46 / BNE ->EAD8` uploads by $46 (C0/7F62 / 7F5D /
// 7F58) and ends `JSL FD:C1EE / STZ $52 / BRL EC15`, past C0/EB79-EC13 (6ECB, 712E, ECA3, B1B2, the edge columns).
// Bit 5 (C0/EC77) and any other value fall into EB79. field_tile_copy_e5.md.
int CtFieldNmiTilemapArm(uint8_t v46) {
  if (!v46) return 0;                                 // EAD3 BNE, else EAD5 BRL EB79
  if (v46 <= 4) return 1;                             // EAD8-EB43, the four CMPs
  return (v46 & 0x18) != 0;                           // EB46 BIT #08 / EB5A BIT #10; EB6E BIT #20 falls into EB79
}

// One frame of C0/179A's branch (the main loop is inside it: nothing but this and the NMI runs).
void ctXferStyleFrame(CtScene* sc) {
  uint8_t* s = sc->mem->s;
  int st = sc->xferStyle & 7, k = ++sc->xferStep, v46 = 0;
  switch (st) {
  case 1: if (k == 1) { ctXferBuild(s, 0); ctXferReorigin(sc, 0); v46 = 1; s[FV_TILE_COPY_STYLE] = 0; ctXferUpload(s, FR_TILEMAP_VRAM_ADDR); } break;
  case 2: if (k == 1) { ctXferBuild(s, 1); ctXferReorigin(sc, 1); v46 = 2; s[FV_TILE_COPY_STYLE] = 0; ctXferUpload(s, FR_TILEMAP_VRAM_ADDR + 2); } break;
  case 3: if (k == 1) { ctXferBuild(s, 0); v46 = 3; s[FV_TILE_COPY_STYLE] = 0; ctXferUpload(s, FR_TILEMAP_VRAM_BACK); }
          else if (k == 2) { ctXferBuild(s, 1); ctXferSwapBg1(s); ctXferReorigin(sc, 0); ctXferReorigin(sc, 1); v46 = 2;
                             ctXferUpload(s, FR_TILEMAP_VRAM_ADDR + 2); }
          else if (k == 3) { ctXferBuild(s, 0); ctXferSwapBg1(s); ctXferReorigin(sc, 0); v46 = 1; ctXferUpload(s, FR_TILEMAP_VRAM_ADDR); }
          break;
  case 4: if (k == 1) { ctXferBuild(s, 2); ctXferReorigin(sc, 2); v46 = 4; s[FV_TILE_COPY_STYLE] = 0; ctXferUpload(s, FR_TILEMAP_VRAM_ADDR + 4); } break;
  }
  CtHdmaTableBuild(s);                                // C0/00DE: JSL FD/C2C1 (a table set built, $0153 bit 0 flips)...
  if (kXferStyleFrames[st] && k == kXferStyleFrames[st]) {   // 17BF / 17E8 / 185C / 1885 JSR C0/87F1: the right columns
    CtVmBgRightCols87F1(s);                           //   beside the rebuilt window, laid down by the NMI that follows
    CtVmBgEdgeNmi(s);
  }
  ctObjSlotFrame(sc);                                 //   ...JSL FD/FFF7
  if (v46) { s[FR_NMI_TILEMAP_JOB] = (uint8_t)v46; sc->xferNmi46 = 1; }
  if (k == kXferStyleShown[st]) {                     // this frame's NMI upload is the one the picture shows
    const int* o = sc->xferOp;
    ctTileCopyQueue(sc, o[0], o[1], o[2], o[3], o[4], o[5], o[6] | CT_TC_RENDER);
  }
  if (k >= kXferStyleFrames[st]) sc->xfer = 3;       // the last wait: the branch returns into C0/00A7
}

// After C0/00BF's pass (the one C0/1784 runs inside the align loop): C0/1787 `LDA $38 / BEQ ->1790`.
void ctXferAfterVm(CtScene* sc) {
  uint8_t* s = sc->mem->s;
  if (sc->xfer == 1) {
    if (s[FV_CAMERA_ALIGN_BUSY]) return;                           // 178B JSR EC60 / BRA 1781: another align frame
    CtVmTileCopyAF4E(s);                             // 1790 JSR C0/AF4E, on $013E-$0144 as they stand now
    int* o = sc->xferOp;                             //   (this frame's pass may have staged a newer op 0xE5)
    o[0] = s[FV_TILE_COPY_SRC]; o[1] = s[FV_TILE_COPY_SRC + 1]; o[2] = s[FV_TILE_COPY_SRC_END]; o[3] = s[FV_TILE_COPY_SRC_END + 1];
    o[4] = s[FV_TILE_COPY_DST]; o[5] = s[FV_TILE_COPY_DST + 1]; o[6] = s[FV_TILE_COPY_PLANE_MASK];
    if (o[6]) ctTileCopyQueue(sc, o[0], o[1], o[2], o[3], o[4], o[5], o[6] | CT_TC_COLL);   // the planes the port
    ctObjSlotFrame(sc);                              // 1793 JSL FD/FFF7                     //   keeps outside WRAM
    sc->xferStyle = s[FV_TILE_COPY_STYLE]; sc->xferStep = 0;     // 1797 JSR EC60; 179A LDA $45 on the next frame
    sc->xfer = kXferStyleFrames[sc->xferStyle & 7] ? 2 : 3;
    if (getenv("CT_XFERTRACE"))
      printf("xfer: t%d C0/1790 AF4E %02X%02X %02X%02X %02X%02X mask %02X style %d\n", gVmTick,
             o[1], o[0], o[3], o[2], o[5], o[4], o[6], sc->xferStyle);
  } else if (sc->xfer == 3) sc->xfer = 0;            // the frame the branch returned into is over
}

// C0/0C9A-0CC4, the pending change's commit: files where the party was ($0105-$0109), copies the staged
// $0112/$0114/$0116 into $0100-$0104 and leaves the main loop (0CC0 `BRL C0/0000`). Once only: run twice, C0/0C9D
// would file the destination as the origin. field_op_e0_fadechange.md.
void CtSceneExitCommit(CtScene* sc) {
  if (!sc || sc->exitCommitted) return;
  int po = sc->playerObj >= 0 ? sc->playerObj * 2 : 0;   // the ROM reads the lead offset from $0197
  CtWramCommitLocation((CtWram*)sc->mem, po);
  // The destination is read back from the committed words $0100/$0102/$0103/$0104, as the ROM's loader does
  // (C0/0066 dispatches on $0100), so an op 0xE0 and a positional map exit go through the same five bytes.
  // The immediate variants are another path: 0xDD/0xDE (C0/3B1B) write $0100 on the spot and leave the
  // delivery to the next reboot; 0xDF/0xE1 (C0/3B4B) reboot themselves at the vblank.
  sc->lcLoc    = ram8(sc->mem, MR_FIELD_LOCATION) | (ram8(sc->mem, MR_FIELD_LOCATION + 1) << 8);
  sc->lcX      = ram8(sc->mem, MR_FIELD_LEAD_TILE_X);
  sc->lcY      = ram8(sc->mem, MR_FIELD_LEAD_TILE_Y);
  sc->lcFacing = ram8(sc->mem, MR_FIELD_LEAD_FACING) & 3;
  sc->lcStyle  = 0;
  sc->locChange = 1;
  sc->exitCommitted = 1;
}

