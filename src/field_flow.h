// field_flow.h - field.c main()'s frame-loop blocks for the field's flow (field_flow.c): the menu's X press, a text box's
// open, the wide latch, a resume's end, the door, the move, the transfer consumer, the fades, a $C3 sequence's steps and
// the menu phase. Moved out of field.c (docs/ROADMAP.md D8). Private to the Belthasar program; needs field_main.h
// (FieldMain) before it.
#ifndef CT_FIELD_FLOW_H
#define CT_FIELD_FLOW_H
#include "field_main.h"   // FieldMain

void fieldMenuOpenInput(FieldMain* fm);
void fieldPauseInput(FieldMain* fm);
void fieldTextboxOpenFrame(FieldMain* fm);
void fieldWideLatchFrame(FieldMain* fm);
const CtFrameSheetObjs* fieldWideObjs(void);
void fieldWideObjsPlace(const FieldMain* fm);
int fieldWideObjFrame(int o);
const uint8_t* fieldWideObjRow(int o);
int fieldWideObjPal(int o);
void fieldWideObjTintsFill(const FieldMain* fm);
int fieldWidePaintKey(const FieldMain* fm, int o, int ay);
void fieldWideReset(void);                               // another scene or a restored state: what the sides remember goes
void fieldWideObjsDraw(FieldMain* fm, const CtFrameMap* map, const CtFrameWindows* fw, const CtStencilSrc* sten, CtHdFrame* hd, int front);
int fieldFarObjFrame(FieldMain* fm, AnimPlay* play, int o, int sp, int moving, int facing, int none);
void fieldResumeEnd(FieldMain* fm);
void fieldMenuExchDone(FieldMain* fm);   // a mode-5 visit (the party exchange) is over
void fieldDoorFrame(FieldMain* fm);
void fieldMoveFrame(FieldMain* fm);
void fieldTransferConsumer(FieldMain* fm);
void fieldFadeFrame(FieldMain* fm);
void fieldSequenceFrame(FieldMain* fm);
void fieldMenuPhaseFrame(FieldMain* fm);
void fieldMenuAbandon(FieldMain* fm);
int fieldSoftReset(FieldMain* fm, int nmiOff);
void fieldPadFrame(FieldMain* fm);
void fieldVisitsAbandon(FieldMain* fm);
void fieldResetAsk(void);                                // the options' "Restart the game", confirmed
void fieldResetAskFrame(FieldMain* fm);                  // ...at the head of every frame, until the reset is taken

// The loads' and the title's SPC leads (field.c and here)
#define LOAD_SPC_LEAD (5751L + 3060L)   // master cycles from the vblank to C0/1B73's JSL C7:0004 (the traces' mean)
#define LOAD_NMIOFF_AT (5751L - 716L)   // ...and to C0/0B5D's NMI-off write, where the walk's W starts (0B5D -> 0B86: 716)
#define STAGE_END_SPC_LEAD (4252L + 218L + 4008L)   // the vblank -> C0/1B73's JSL out of an overlay machine's END (below)
// ...and an END that runs the teardown $3177 (five driver resets, $7E:377E's posts and echo polls): from the last echo
// poll's exit (`7E:37A5 RTS`) to C0/1B73's `JSL C7:0004` via 303B's `JML C0:0000`, C0/0B5A and C0/0B86 (measured with
// --cputrace on the attract's first title exit). The teardown's posts leave the SPC at that exit.
#define STAGE_TEARDOWN_SPC_LEAD 4148L
// The Gate warp's exit (FD's tail -- FD/EAB7's restore, FD/EAC8's blank -- then `JML $C0:0000`, C0/0B5A, C0/0B86): the
// load's first `JSL C7:0004` (C0/1B73) makes its first store 63,866 master cycles past the vblank on the rule's cartridge
// (MEASURED, route leg 29's arrival in loc 008: `$2143 = FF at C7/0623` on line 9 h 1122, PEEK_APUTRACE); the lead is that
// less the JSL's own way to its first store.
#define GATE_WARP_SPC_LEAD 63090L
// Ops DF / E1's reboot (C0/3B71's spin -> C0/3B79-3B8F -> C0/0B4E -> `BRL C0:0000` -> C0/0B5A -> C0/0B86): the field
// NMI's pad latch, the NMI-off stretch to C0/0B86 (line 229 h 190, 5,646 past the vblank), then C0/0B86 -> the JSL as in
// LOAD_SPC_LEAD (measured with --cputrace on the attract's hub DF and on the staff roll's E1 05B -> 05C).
#define REBOOT_SPC_LEAD (5646L + 3060L)
// The reset (C0/000E), measured from power-on with --cputrace: C0/0053's `JSL C7:0000` at 676,798 (after the clears'
// DMA); the upload and its tail to C0:0057 (CtAudioColdBoot); C0/0057's C2/8D6A SRAM scan to C0/005D, 102,888 on a blank
// cart; C0/005D -> C0/0066 -> C0/0B86 -> the first location JSL at C0/1B73, 3,946 more.
// The title's opening (entry 2, `FF 02`): one NMI-off stretch from C3:0014 (`STA $4200 = 01`, 4,468 past the vblank) to
// $7E:3019's `STA $4200 = A1`, measured with --cputrace: C3:0014 -> the first $377E of $3177's driver reset; the last
// $377E's return (30F6) -> $3775's JSL C7:0004 for the song; the spin's end ($5AB1) -> $3019's NMI on. The JSLs and the
// spin are the loader clock's own.
#define TITLE_OPEN_AT 4468L
#define TITLE_RESET_LEAD 5950182L
#define TITLE_SONG_LEAD 5669358L
#define TITLE_TAIL 302722L
#define RESET_LOAD_SPC_LEAD (RESET_SRAM_SCAN + 3946L)   // the upload's RTL -> the reset load's first JSL C7:0004

// field.c's, used here
int fieldBattleBootPost(CtAudio* audio, CtScene* vm);
int fieldChestBump(uint8_t* w7, int ci);
void fieldDoorListPrint(void);
void fieldRingSpan(int lo, int hi, int known);
void seqCommonInitWram(uint8_t* w, uint8_t seq);
void stagePicFieldRegs(const uint8_t* w);
#endif
