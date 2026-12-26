// ct_vm_textbox.c -- the textbox unpark (the box machine's own $0129), out of ct_vm.c (D8).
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
#include "ct_vm_textbox.h"

// ---- Textbox unpark: the box machine's own $0129 (disasm/notes/field_textbox_unpark.md) ----
// The six textbox ops (0xBB/0xC1/0xC2, 0xC0/0xC3/0xC4) park while $0129 != 0 (op 0xC2: C0/3606 `LDA $29 / BNE`); the
// script resumes on the object's first visit after the close ramp C0/2032 clears it (C0/204F).
void CtSceneAdvance(CtScene* sc) {
  if (!sc || !sc->textbox) return;
  setRam8(sc->mem, MR_FIELD_TEXTBOX_STATE, 0x0D);                   // C0/2081 LDA #0D / STA $29: the close state
  setRam8(sc->mem, MR_FIELD_TEXTBOX_HEIGHT, 0x28);                   // C0/1FF8's full-open value, so the ramp is whole
  sc->tbCloseArmed = 1;                          // ...and C0/2081 returns: the 0x0D arm (C0/2032) is only
                                                 //   dispatched on the box machine's next frame
}
// The same C0/2081 for the host's treasure box (no script parked on it): `LDA #0D / STA $29` and the ramp from the box
// machine's next frame. MEASURED on the rule's cartridge, playthrough leg 93 ("Got 1 Dark Mail!", A on f26096): `$0129`
// 0D with `$0127` still 28 on f26097, 24 on f26098; the port had ramped on the press's own frame.
void CtSceneTextboxCloseArm(CtScene* sc) {
  if (!sc) return;
  setRam8(sc->mem, MR_FIELD_TEXTBOX_STATE, 0x0D);
  sc->tbCloseArmed = 1;
}
// C0/2126's end: the typewriter has drawn the page's last character (the host owns that string), so the
// machine leaves state 6: 21D8 `LDA #07 / STA $29 / LDA #81 / STA $36` and 21C2 `LDX #FFFF / STX $34`.
// (The $0216 arm at 21A8, an in-string pause, is CtSceneTextboxPause.)
void CtSceneTextboxRevealDone(CtScene* sc, int pendingCode) {
  if (!sc || ram8(sc->mem, MR_FIELD_TEXTBOX_STATE) != 6) return;
  setRam8(sc->mem, MR_FIELD_TEXTBOX_STATE, 7);
  // $0134 := FFFF (wait for A) on 21C2 / 21D3 only: the end of the string (0), a waiting page (0B/0C), a waiting
  // line (07/08). A self-turning page (09/0A, 2181) and a full window met on a line code (05/06, 21CB) reach 21D8
  // directly and leave $0134 as it is (0 after the last press), so state 7 advances by itself (tbMachineTick).
  int self = (pendingCode == 0x05 || pendingCode == 0x06 || pendingCode == 0x09 || pendingCode == 0x0A);
  setRam8(sc->mem, FR_TEXTBOX_UPLOAD_REQ, 0x81);                   // 21DC LDA #81 / STA $36: the NMI uploads the last line once more
  if (!self) { setRam8(sc->mem, FR_TEXTBOX_WAIT, 0xFF); setRam8(sc->mem, FR_TEXTBOX_WAIT + 1, 0xFF); }
  // $0215 = the control code the text engine stopped on. State 7 reads only this from C0/2126's work (C0/2024
  // `LDA $0215 / BNE ->2056`): non-zero means another page follows, so the cursor does not arm and the press
  // turns the page; zero means the string is exhausted (the option page). The host passes the code.
  setRam8(sc->mem, BR_MSG_ENGINE_ANSWER, (uint8_t)pendingCode);
}
// The typewriter met an in-string pause (`03 n`, C2/5945): C0/2176 -> 21A8. n != 0: $0134 = n * 15, $0129 = 7;
// n == 0: 21AB -> 21D8, $0134 left as it stands. The countdown is state 7's. textbox.md.
void CtSceneTextboxPause(CtScene* sc, int n) {
  if (!sc || ram8(sc->mem, MR_FIELD_TEXTBOX_STATE) != 6) return;
  setRam8(sc->mem, BR_MSG_ENGINE_ANSWER, 0x03); setRam8(sc->mem, BR_MSG_PAUSE_LENGTH, (uint8_t)n);
  setRam8(sc->mem, MR_FIELD_TEXTBOX_STATE, 7);
  if (n) {
    unsigned t = (unsigned)n * 15u;
    setRam8(sc->mem, FR_TEXTBOX_WAIT, (uint8_t)t); setRam8(sc->mem, FR_TEXTBOX_WAIT + 1, (uint8_t)(t >> 8));
    setRam8(sc->mem, FR_TEXTBOX_UPLOAD_REQ, 0x01);
  } else setRam8(sc->mem, FR_TEXTBOX_UPLOAD_REQ, 0x81);
}
// State 7's page advance, C0/2086 `LDA #08 / STA $29`: the machine re-decodes (8), counts (9-B) and resumes
// the typewriter (C -> 6).
void CtSceneTextboxPage(CtScene* sc) {
  if (!sc || ram8(sc->mem, MR_FIELD_TEXTBOX_STATE) != 7) return;
  setRam8(sc->mem, MR_FIELD_TEXTBOX_STATE, 8);
  sc->tbPageArmed = 1;                           // ...and 2086 returns: 1FB4 is the machine's next frame (as 2081's 0x0D)
}
// The host's view: the box is dismissed while the VM is still parked. The window is the box machine's (created at
// C0/1FCD, cleared by the close ramp's tail 204D-2055), so both post-dismiss states, 0x0D and 0, are "not an open
// box". field_textbox_unpark.md.
int CtSceneTextboxUnparking(const CtScene* sc) {
  if (!sc || !sc->textbox) return 0;
  uint8_t st = (uint8_t)ram8(sc->mem, MR_FIELD_TEXTBOX_STATE);
  return st == 0x0D || st == 0;                  // C0/2081's close state, or C0/204D's cleared one
}

int CtSceneTextboxChoice(const CtScene* sc) { return sc->textbox ? sc->tbChoice : 0; }
int CtSceneTextboxResumeArmed(const CtScene* sc) { return sc ? gTbResumeArmed : 0; }   // see tbMachineTick, 2096
// Decision-box option-line range (op 0xC0/0xC3/0xC4 operand 2): returns 1 and fills the first/last option line
// within the option page, so the renderer can place the cursor (leading spaces cannot tell prompt continuation
// lines from option lines). 0 = no choice.
int CtSceneTextboxOptLines(const CtScene* sc, int* first, int* last) {
  if (!sc->textbox || !sc->tbChoice || sc->tbOpt < 0) return 0;
  if (first) *first = (sc->tbOpt >> 2) & 3;
  if (last)  *last  = sc->tbOpt & 3;
  return 1;
}
int CtSceneTextboxOp(const CtScene* sc) { return sc->textbox ? sc->tbOp : 0; }
int CtSceneTextboxObj(const CtScene* sc) { return sc->textbox ? sc->tbObj : -1; }

// Op 0xC8 (C0/3757, move.c's CtVmMenuReqFamily) leaves its request in WRAM: $0117 bit 6 outstanding (only 376D sets
// it) and the operand in $0125. The main loop's C0/0CF2 turns the operand into a menu mode: $00 -> mode 5 (the party
// exchange, C0/0D04 BRL 19C7); >= $80 -> (operand ROL x3) & 3 with X = operand & $3F (0D09-0D16: $C0+ = 3, the naming
// screen; $80-$BF = 2, the shop); odd -> mode 0 (0D00, the load / new-game shell, screen $0E); even -> mode 6 (0CFC, the
// save point's save, screen $0B). The host reads the request here and answers it with the menu's return (see
// c8Return). menu2_form_screen.md, shop_screen.md.
static int c8Arg(const CtScene* sc) { const uint8_t* s = sc->mem->s; return (s[FR_TRANSFER_REQ] & 0x40) ? s[FV_MENU_OP_OPERAND] : -1; }
// C0/0D33-0D39 (the menu's return) and C0/19EB-19F7 (the exchange's, gated on the bit): `LDA #40 / TRB $17 / TSB $18`,
// so the op's next visit takes the ack (3774) and steps over itself.
static void c8Return(CtScene* sc) {
  uint8_t* s = sc->mem->s;
  if (!(s[FR_TRANSFER_REQ] & 0x40)) return;                                   // 19ED BIT #40 / BEQ
  s[FR_TRANSFER_REQ] = (uint8_t)(s[FR_TRANSFER_REQ] & ~0x40); s[FR_ACK_FADE_FLAGS] = (uint8_t)(s[FR_ACK_FADE_FLAGS] | 0x40);
}
// Name-entry screen (mode 3, operand >= $C0): the char id being named (X = operand & $3F), or -1 if no screen is up.
int CtSceneNaming(const CtScene* sc) { int a = c8Arg(sc); return (a >= 0xC0) ? (a & 0x3F) : -1; }
// The mode-0 load/new-game shell request (odd operand < $80 -> C0/0D00). -1 = not up; else the raw operand.
int CtSceneLoader(const CtScene* sc) { int a = c8Arg(sc); return (a > 0 && a < 0x80 && (a & 1)) ? a : -1; }
// Mode 2, the shop (operand $80-$BF -> C0/0D09 -> C2/8000 -> screen $0C), and the two modes that park in its fields:
// mode 6, the save point (an even operand), and mode 5, the exchange (`C8 00`). -1 = none; else the raw operand (the
// shop number is operand & $3F).
int CtSceneShop(const CtScene* sc) { int a = c8Arg(sc); return (a >= 0 && a < 0xC0 && !(a < 0x80 && (a & 1))) ? a : -1; }
int CtSceneSavePoint(const CtScene* sc) { int a = CtSceneShop(sc); return (a > 0 && !(a & 0x80)) ? a : -1; }
int CtSceneExchange(const CtScene* sc) { return CtSceneShop(sc) == 0 ? 1 : 0; }   // `C8 00`: mode 5
void CtSceneShopDone(CtScene* sc) { c8Return(sc); }
// The $C3 special-sequence request (op 0xFF, operand < $90 -> C0/3FE0 `JML $C3:0000`). -1 = none.
int CtSceneSequence(const CtScene* sc) { return sc->seqHas ? sc->seqReq : -1; }
void CtSceneSequenceDone(CtScene* sc) { sc->seqReq = 0; sc->seqHas = 0; sc->ffFade = 0; }
// op 0xFF < $90 met a lit screen: its first `DEC $19` ran in the op's frame and the loop C0/3FC1-3FD1 is still owed.
int CtSceneFfFading(const CtScene* sc) { return sc ? sc->ffFade : 0; }
// CtSceneReboot: op 0xDF/0xE1 asked for a reboot. CtSceneGateWarp: the bank-$FD gate warp request (op 0xFF,
// operand $80-$8F -> C0/3FE8/3FF0/3FF8/3FFC), -1 = none.
int CtSceneReboot(const CtScene* sc) { return sc->rebootReq == 1 ? 1 : 0; }
// Op FF 96 (C0/4181) is spinning toward the reset entry FD/C000 (rebootReq 3); CtSceneRebootDone takes it too.
int CtSceneColdReset(const CtScene* sc) { return sc->rebootReq == 3 ? 1 : 0; }
void CtSceneRebootDone(CtScene* sc) { sc->rebootReq = 2; }
int CtSceneGateWarp(const CtScene* sc) { return sc->warpReq ? sc->warpReq : -1; }
void CtSceneGateWarpDone(CtScene* sc) { sc->warpReq = 0; sc->ffFade = 0; }
// 1 while a parked op has left the field main loop C0/0097..00BD, the loop whose C0/00A1 `JSR C0/18D9` is the only
// caller of the X-button poll in bank $C0. op 0xC8 (C0/0CEA `JSR C0/0B4E`, C0/0D18 `JSL $C2:8000`: naming, the load
// shell, every mode) runs the menu program's own loop until it returns; op 0xFF < $90 (C0/3FD3 `JSR C0/0B4E / LDX
// #06FF / TXS`, then `JML $C3:0000` or the $FD warp) and op 0xDF/0xE1 (spin on $4210, reboot) never come back.
int CtSceneOffMainLoop(const CtScene* sc) {
  return c8Arg(sc) >= 0 || sc->seqHas || sc->warpReq || sc->rebootReq;
}
// The main loop is parked; asked before this frame's tick. A sound op's `JSL C7/0004` that crosses frames holds the
// CPU inside the VM visit, and so does C0/21E1's entry 0C (C0/264F): no leg of the loop runs on those frames, and
// the return frame resumes after the VM, at C0/A810. song_load_freeze.md.
int  CtSceneMainLoopParked(const CtScene* sc) { return sc ? (sc->sndPostResumeFreeze || sc->sndWait > 0 || gE0CWait != 0) : 0; }
int  CtSceneFrameLegsOn(void) { return legsOn() && gRomImg != NULL; }   // the drain (C0/CA76) writes $0F01,X every tick
// Field calls this after the player confirms a name (its record written): the blocked 0xC8 op resumes the
// script on the next tick (like CtSceneAdvance for textboxes).
void CtSceneNameDone(CtScene* sc) { c8Return(sc); }

// Active-party char-id at slot 0/1/2 (ROM $7E:2980/81/82). $7E2980 maps to mem.s[0x2980].
// With no scene (sc==NULL) report the new-game default party the field engine seeds: Crono in
// slot 0, slots 1/2 empty (0x80) -- so dialogue name resolution works in scene-free contexts.
int CtSceneParty(const CtScene* sc, int slot) {
  if (slot < 0 || slot > 2) return 0x80;                   // out of range = empty
  if (!sc) return slot == 0 ? 0x00 : 0x80;                 // new-game default (Crono only)
  return sc->mem->s[BR_PARTY_CHAR_ID + slot];
}

// The names the new game's op 0x4E writes to $7E:2C23, as ASCII: the labels of the headless reports and the text of a
// caller without a scene.
const char* CtNewGameName(int id) {
  static const char* const n[8] = { "Crono", "Marle", "Lucca", "Robo", "Frog", "Ayla", "Magus", "Epoch" };
  return (id >= 0 && id < 8) ? n[id] : "";
}
// A name record: up to five CT charset codes, ended by a 00 (C2/5D45; the menus' string engine, C2/EF7E, ends at the 00
// too). The naming screen writes A0-F3 (its keys, FF/C9AC) and FF (a letter erased with B, C2/E300). FF draws what the
// typed space EF does: nothing, 4 px wide in the box (C2/60E6 + 4F and + 5F), one empty cell in the menus.
char CtCodeChar(uint8_t c) {
  if (c >= 0xA0 && c <= 0xB9) return (char)('A' + (c - 0xA0));
  if (c >= 0xBA && c <= 0xD3) return (char)('a' + (c - 0xBA));
  if (c >= 0xD4 && c <= 0xDD) return (char)('0' + (c - 0xD4));
  return (char)(c >= 0x80 && c <= 0xF3 ? c : 0xEF);
}
char* CtNameText(const uint8_t* rec, char out[8]) {
  int o = 0;
  for (; rec && o < 5 && rec[o]; o++) out[o] = CtCodeChar(rec[o]);
  out[o] = 0;
  return out;
}

int CtResolveNames(const char* in, int len, char* out, int cap, const CtScene* sc) {
  int o = 0;
  int numCur = 0x0200;                                      // C2/5815 `LDX #0200 / STX $3D`, once per string
  if (cap <= 0) return 0;
  for (int i = 0; i < len && o < cap - 1; i++) {
    unsigned char c = (unsigned char)in[i];
    if (c == 0x01 && i + 1 < len) {                         // name-substitution marker
      unsigned char code = (unsigned char)in[++i];
      if (code >= 0x0D && code <= 0x0F) {                   // {num}: C2/5953 / 5985 / 59C8
        // `LDA [$3D]` 1, 2 or 3 bytes little-endian, the cursor advancing past them (INC $3D), then C2/615E /
        // 6180 / 61BD into 3 / 5 / 8 decimal digits and C2/5DAD / 5D91 / 5D56 drop the leading zeros down to
        // one digit: the plain decimal of the value. ($02A1 selects C2/5CC0's hex arm instead; the field leaves
        // it 0.) Without a scene there is no RAM to read: keep the tag.
        int w = code - 0x0C;
        if (!sc || !sc->mem) { const char* t = "{num}"; for (; *t && o < cap - 1; t++) out[o++] = *t; continue; }
        unsigned long v = 0;
        for (int k = 0; k < w; k++) v |= (unsigned long)sc->mem->s[(numCur + k) & 0xFFFF] << (8 * k);
        numCur += w;
        char nb[12]; snprintf(nb, sizeof nb, "%lu", v);
        for (const char* t = nb; *t && o < cap - 1; t++) out[o++] = *t;
        continue;
      }
      if (code == 0x1F) {                                   // {item}: C2/5B9B
        // `LDA $7F0200 / AND #00FF`: the item id is the script's local 0, times 11 + `$0B5E` + 1 in bank $CC (the icon
        // byte, then the name); C2/5D23 takes up to 10 bytes, ending at the first 0xEF. Without a scene: keep the tag.
        // text.md.
        if (!sc || !sc->mem || !gRomImg) { const char* t = "{item}"; for (; *t && o < cap - 1; t++) out[o++] = *t; continue; }
        uint32_t at = 0x0C0B5Fu + (uint32_t)sc->mem->l[0] * 11u;
        for (int k = 0; k < 10 && at + (uint32_t)k < (uint32_t)gRomImgLen && o < cap - 1; k++) {
          uint8_t b = CtRomByte(gRomImg, gRomImgLen, (long)(at + (uint32_t)k));
          if (b == 0xEF) break;                             // C2/5D28 `CMP #EF / BEQ`
          out[o++] = (b == 0xFF) ? ' ' : (char)b;
        }
        continue;
      }
      int rec = -1;
      if (code >= 0x13 && code <= 0x19) rec = code - 0x13;  // Crono..Magus by char-id (C2/5B15)
      else if (code == 0x1A) rec = 0;                       // Crono, hardcoded (C2/5B3B)
      else if (code == 0x20) rec = 7;                       // Epoch ($7E:2C4D, C2/5BD6)
      else if (code >= 0x1B && code <= 0x1D) {              // active-party slot 0/1/2 (C2/5B70)
        int cid = CtSceneParty(sc, code - 0x1B);            // sc==NULL -> 0x80 -> empty (nothing)
        rec = (cid >= 0 && cid <= 6) ? cid : -1;            // empty/invalid slot prints nothing
      }
      if (rec >= 0) {                                       // the record in RAM (C2/5FD8 = $7E:2C23 + 6 * id)
        char nm[8];
        const char* p = sc && sc->mem ? CtNameText(sc->mem->s + BR_CHAR_NAME + rec * 6, nm) : CtNewGameName(rec);
        for (; *p && o < cap - 1; p++) out[o++] = *p;
      }
      continue;
    }
    out[o++] = in[i];
  }
  out[o] = 0;
  return o;
}
// Drain one queued scripted tile copy (sl,st,el,eb,dl,dt,flags); 1 if out[] was filled.
int CtScenePollTileCopy(CtScene* sc, int out[7]) {
  for (int i = 0; i < sc->tcN; i++) {
    for (int k = 0; k < 7; k++) out[k] = sc->tcQ[i][k];
    sc->tcN--;
    memmove(sc->tcQ[i], sc->tcQ[i + 1], sizeof(sc->tcQ[0]) * (sc->tcN - i));
    return 1;
  }
  return 0;
}
int CtScenePollLocChange(CtScene* sc, int* loc, int* x, int* y, int* facing, int* style) {
  if (!sc->locChange) return 0;
  sc->locChange = 0;                                 // one-shot: drain it
  // CT_LOCTRACE=1: one line per committed location change, including field-to-field hops (the host's
  // `reboot:` line fires only when a sequence ends). The counterpart of the oracle's `--monitor 7E0100:2 --diff`.
  { static int t = -1; if (t < 0) t = getenv("CT_LOCTRACE") ? 1 : 0;
    // stdout, like the host's `reboot:` / `sequence:` / `ow-op05:` lines, so a piped run keeps them in order.
    if (t) printf("loctrace: -> loc %03X tile(%d,%d) facing=%d style=%d\n",
                  sc->lcLoc & 0x1FF, sc->lcX, sc->lcY, sc->lcFacing, sc->lcStyle); }
  if (loc) *loc = sc->lcLoc;
  if (x) *x = sc->lcX;
  if (y) *y = sc->lcY;
  if (facing) *facing = sc->lcFacing;
  if (style) *style = sc->lcStyle;
  return 1;
}
int CtSceneExplore(const CtScene* sc) { return sc->explore; }
// The host says whether this frame is a C0/2848 ramp frame (the location load's fade-in) or a C0/0097
// main-loop frame. Only the field host knows (the ramp is a loop inside the loader, not a WRAM state);
// every other VM host leaves it 0, i.e. main loop.
void CtSceneSetLoadFadeIn(CtScene* sc, int on) { if (sc) sc->loadFadeIn = on ? 1 : 0; }
int CtSceneBright(const CtScene* sc) { return sc->bright; }
// sc->bright is $0119's low nibble; the host's C0/2848 ramp steps the WRAM byte, so it re-reads it here.
void CtSceneSyncBright(CtScene* sc) { if (sc) sc->bright = ram8(sc->mem, FR_INIDISP_SHADOW) & 0x0F; }
void CtSceneHeadLatch(CtScene* sc) { if (sc) { sc->head117 = (uint8_t)ram8(sc->mem, FR_TRANSFER_REQ); sc->head117Set = 1; } }
// C0/0C8A's drain will commit this frame: $0117 bit 7 at the frame's head and $0119 at 0 or negative (see CtSceneTick).
int CtSceneExitDrainDue(const CtScene* sc) {
  if (!sc || sc->sndFrozenTick || sc->loadFadeIn) return 0;
  uint8_t d117 = sc->head117Set ? sc->head117 : (uint8_t)ram8(sc->mem, FR_TRANSFER_REQ);
  int fc = ram8(sc->mem, FR_INIDISP_SHADOW);
  return (d117 & 0x80) && (fc == 0 || (fc & 0x80));
}
int CtSceneActorMoveAnim(const CtScene* sc, int i) {
  if (i < 0 || i >= sc->nobj) return 0;
  return sc->actors[i].moveAnim;
}
// C0/72B4 called by itself -- no `$0154` gate, no class dispatch: the battle staging's call for a HIDDEN enemy (C0/05EB
// `LDA $1A81,Y / BPL ->05F9 / STY $6D / PHX / PHY / JSR C0/72B4`), whose object never took a palette; `$0F81,Y` is read
// right after it for the staged record's palette byte.
int CtScenePalAlloc72B4(CtScene* sc, int obj) { return sc ? palAllocScan(sc->mem, obj * 2, 1, 4) : 0; }

int CtSceneActorPrio(const CtScene* sc, int i) {
  // Op 0x8E byte (C0/4C74): bit 7 = auto (position-based, from the foot tile props); else fixed OAM
  // priorities: bits 4-5 = upper half, bits 0-1 = lower half (0-1 = behind all of BG1, invisible in rooms,
  // 2 = under prio-1 BG tiles, 3 = over them).
  if (i < 0 || i >= sc->nobj) return 0x80;
  // Read from $0F80,X: filled with 0x80 by the location load (CtSceneCreateIn), stored by op 0x8E (C0/4C7C,
  // vmPlaceOp) and carried by a WRAM seed. `8E 00` (fixed prio 0) parks a loaded object behind the BG.
  return ram8((Mem*)sc->mem, FV_OBJ_PRIO_MODE + (uint32_t)i * 2) & 0xFF;
}
int CtSceneActorScripted(const CtScene* sc, int i) {
  if (i < 0 || i >= sc->nobj) return 0;
  return sc->st[i].addr >= 0 && sc->st[i].prio < 7;  // a requested call (activate, touch, 04, ...)
}
int CtSceneActorAtB0(const CtScene* sc, int i) { return (i >= 0 && i < sc->nobj && i < 64) ? sc->atB0[i] : 0; }
int CtSceneActorMode(const CtScene* sc, int i) { return (i >= 0 && i < sc->nobj) ? vmMode(sc, i) : -1; }  // $1100 probe

