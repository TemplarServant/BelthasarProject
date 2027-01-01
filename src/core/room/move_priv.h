// move_priv.h -- what move.c and the files cut from it share and nothing else reads.
#ifndef CT_MOVE_PRIV_H
#define CT_MOVE_PRIV_H
#include <stdint.h>
#include "move.h"
#include "battle_ram.h"
#include "field_vm.h"

// A byte of the ROM the sprite engine reads (the sprite tables, frames, palettes, tiles): the container's named
// table when one covers it (CT_ASSET_TABLE, romview.h), else the ROM's.
#define MR(o) CtRomByte(rom, 0x400000L, (long)(o))
enum {
  BANK_BYTES     = 0x10000,   // a bank of the ROM or of the work RAM: the most a DMA or an unpacked sheet can fill
  CGRAM_LIVE_AFTER_BASE = BR_CGRAM_LIVE - BR_CGRAM_BASE,   // the live CGRAM page behind the base one: the loads write a palette to both
  POSE_BYTES_MAX = 0x600,     // the tiles of the largest pose, 48 of 32 bytes (a 24-piece sprite's two chips a piece)
};
// A 16-bit store of the ROM's (`STA $D9` after REP #20, `STX $C3` after REP #10): the low byte, then the high one.
#define PUT16(r, at, v) do { (r)[at] = (uint8_t)(v); (r)[(at) + 1] = (uint8_t)((v) >> 8); } while (0)
// The scratch of the movers.
enum {
  TMP_VEL_Y        = 0x01DB,   // word: the step's speed down, from the heading and the table $C0:F800 (C0/AD1E, AD32; its sign byte C0/AD7B), added to the object's Y (C0/AD91); C0/AC69 keeps its low byte (C0/AC8C)
  TMP_VEL_X        = 0x01DD,   // word: the same to the right (C0/AD50, AD5D; the sign C0/AD67), added to the object's X (C0/AD89)
  TMP_NEXT_X       = 0x01DF,   // word: the X the step leads to (C0/AD8B); its high byte is the tile's column (C0/AD95)
  TMP_NEXT_PROP1   = 0x01E1,   // the second property byte of the tile the step leads to (C0/ADAC, ADFE)
  TMP_NEXT_PROP2   = 0x01E5,   // ...and the third: bit 7 a wall, bit 6 the priority (C0/ADB2, AE04)
  TMP_PRIO_MODE    = 0x01D9,   // the object's FV_OBJ_PRIO_MODE while its two halves are taken apart (C0/ADD7, ADE0; op 0x8E: C0/4CB7, 4CBE)
  TMP_SPEED_X      = 0x01D9,   // the speed to the side without its sign, added to the other for the choice of walk or run (C0/5638, 5643)
  TMP_SNAP_OWN_POS = 0x01D9,   // word: the object's own X, then Y, to the whole pixel, compared with the target's (C0/30C3, 30CD, 30D9)
  TMP_FACE_TARGET  = 0x01D9,   // word: the object to turn to (C0/55B8, 55DA)
  TMP_ARC_GRAVITY  = 0x01C1,   // op 0x7A's third operand: the object's $1B81, and half of it times the leg's ticks comes off the speed down (C0/4D38, 4DD5-4DEA); the ticks themselves when the leg has none (C0/4DF4)
  TMP_WRAPPER_IP   = 0x01E3,   // word: ops 0xB5 and 0xB6 keep the script's place here over the op they wrap (C0/3546, 354F `STY $E3`, then `LDX $E3`)
  TMP_VIEW_LEFT    = 0x01DB,   // the camera's left column in 16-pixel tiles, taken from the object's X (C0/5480, 548B; op 0x28: C0/6662, 666E)
  TMP_VIEW_TOP     = 0x01DD,   // ...and its top row (C0/5486, 549A; op 0x28: C0/6668, 667E)
};
// The scratch of the sprites: what shows, the animations' clock, and the pieces' way to the OAM.
enum {
  TMP_ACTIVE_LEFT         = 0x01C3,   // the window an object is active in, in tiles: four columns past the camera's left (C0/A8A5, A8D1)
  TMP_ACTIVE_RIGHT        = 0x01C4,   // ...four past its right (C0/A8B1, A8D5)
  TMP_ACTIVE_TOP          = 0x01C5,   // ...two rows above its top (C0/A8BD, A8DD)
  TMP_ACTIVE_BOTTOM       = 0x01C6,   // ...and five below its bottom (C0/A8C9, A8E1)
  TMP_SCROLL_PIXEL_X      = 0x01D9,   // word: the scroll's place inside its 8-pixel column (C0/AB4F)
  TMP_SCROLL_PIXEL_Y      = 0x01DB,   // word: ...and inside its row (C0/AB57)
  TMP_CAMERA_X            = 0x01DD,   // word: the camera in pixels, taken from the object's X (C0/AB65, AB7D)
  TMP_CAMERA_Y            = 0x01DF,   // word: ...and from its Y (C0/AB73, AB92)
  TMP_ANIM_DURATIONS      = 0x01C1,   // word: where the animation's four durations are, 4 * the mode past the object's table (C0/CA26, CA2E)
  TMP_ANIM_NEW_FRAME      = 0x01EE,   // the frame to change to, until FV_OBJ_FRAME takes it (C0/CC0B, CC12; CF2B, CF32; D297, D553, D615)
  TMP_PIECE_SCREEN_X      = 0x01C3,   // word: the object's place on the screen, added to each piece's (C0/B79C, B7AF; C750, C6EB)
  TMP_PIECE_SCREEN_Y      = 0x01C5,   // word: ...its bit 8 and bit 7 choose the clamp (C0/B796, B7E1; C74A, C7E6)
  TMP_PIECE_GROUP         = 0x01D9,   // word: the first record of the pieces in hand, where the backward loop ends (C0/B7A4, B7C1; class 3: C75A, C761)
  TMP_PIECE_GROUP_END     = 0x01E7,   // word: the same for the second and the third group of four (C0/BAC0)
  TMP_PIECE_HIGH_BITS     = 0x01E5,   // the OAM high-table byte as it fills, two bits a piece (C0/B79E, B7BB, B7C5)
  TMP_PIECE_X_BIT8        = 0x01E6,   // this piece's bit 8 of X, ORed into it (C0/B7B9, B7BF)
  TMP_PIECE_GROUP_BIT8    = 0x01E5,   // [0-2] class 3 keeps bit 8 of X of a group's first three pieces here (C0/C6F5, C707, C719), joined at C72D-C735
  TMP_PIECE_RECORDS_LEFT  = 0x01C9,   // class 3's countdown of 24 records (C0/C7E0, C7F5; C7FD, C81A)
  TMP_OAM_CURSOR_MAIN     = 0x01DB,   // word: the main sprite group's next entry in the OAM mirror (C0/B297, B2C4)
  TMP_OAM_CURSOR_GROUP_B  = 0x01DD,   // word: ...group B's (C0/B2A3, B2DC)
  TMP_OAM_CURSOR_GROUP_C  = 0x01DF,   // word: ...and group C's (C0/B292, B2F2)
};
// The scratch of the branch ops. The bytes serve other values in other routines, under other names.
enum {
  TMP_JUMP_DISTANCE = 0x01D9,   // word: how far a taken branch jumps, `STA $D9` before `TXA / CLC / ADC $D9 / TAX` (C0/62C0, C0/6356, C0/664A, C0/66DA, C0/6584, C0/37A6; ops 0xCF and 0xD2: C0/390E, 3912)
};
// The scratch of the party ops and of the loaders of objects and characters.
enum {
  TMP_RELEASE_SAVE_OFFSET = 0x01D9,   // word: level * 128 + object, the place in FV_CALL_SAVE, as TMP_CALL_SAVE_OFFSET is for the calls (C0/32E1, 32E6; C0/34B9, 34BE; C0/350C, 3511)
  TMP_WALK_DEST_X         = 0x01DB,   // op 0xD9: the tile column a member walks to (`96 x y` in its walk program); bit 7 goes into the facing (C0/330D, 3322)
  TMP_WALK_DEST_Y         = 0x01DD,   // ...and the row, likewise (C0/331A, 3326, 3332)
  TMP_REGROUP_IP          = 0x01C3,   // word: op 0xDA's place in the script while it lets a member go (C0/349F, 34DE; C0/34F4, 3531)
  TMP_CHAR_ID             = 0x01D9,   // the playable character asked for: op 0xD3 (a word there: C0/3925, 3933), 0xD4 (C0/3957, 3963), 0xD6 (C0/3A10, 3A1C), the loads (C0/421A, 4224, 426A)
  TMP_JOINER_OBJ          = 0x01DB,   // op 0xD3: the object that holds the character (C0/393B, 3941, 3947)
  TMP_TABLE_ENTRY         = 0x01D9,   // word: an entry's number, added to itself twice for a table of 3-byte pointers (C0/45B1, 45B4; C0/4672, 4675; C0/4521, 4524; C0/4805, 4808; C0/484C, 484F)
  TMP_SPRITE_ID           = 0x01E3,   // the graphics' number, the first byte of the object's record (C0/4624, 466B; C0/4773, 47FE, 4845)
  TMP_OBJ_SLOT_OPERAND    = 0x01E1,   // op 0x83's second operand: the OBJ slot in the low bits, bit 7 for FV_OBJ_STATE 6 (C0/479F, 47EC)
  TMP_TILE_BASE_ROW       = 0x01D9,   // word: the slot's row of tiles, while its column is made (C0/47B6, 47C0)
  TMP_OBJ_SLOT            = 0x01D9,   // the slot, for the template's offset (C0/47C2, 47CB)
};
// The scratch of the ops on the script's variables.
enum {
  TMP_VAR_VALUE    = 0x01D9,   // a byte or a word: the value on its way to a variable (ops 0x50-0x59: C0/68CE, 68DB; 0x4F: C0/68AB; 0x21-0x24: C0/65B6, 6604; 0x7F: C0/6D14; 0xD7: C0/380B, 381C), or what the arithmetic ops take the variable with (C0/6A25, 6A3A; 0x65, 0x66: C0/6B86, 6B9A)
  TMP_VAR_VALUE_Y  = 0x01DB,   // the second value of ops 0x21 and 0x22, the object's tile row (C0/65BB, 65E1)
  TMP_BIT_OPERAND  = 0x01DB,   // ops 0x65 and 0x66: the bit's number, with the page in bit 7 (C0/6B7E, 6B88; C0/6BAC)
  TMP_VAR_OP_IP    = 0x01D9,   // word: the script's place while X indexes the variables (C0/6813, 6824; C0/6830; C0/67BD, 67D2)
};
// The scratch of the ops on the text box, the captions, the change of place, the screen's fade and drift, and an object's
// placement.
enum {
  TMP_DECISION_LINES   = 0x01D9,   // ops 0xC0, 0xC3 and 0xC4's second operand: the choice's last line in bits 0-1, its first in bits 2-3 (C0/3687, 368D)
  TMP_DEST_OPERAND     = 0x01D9,   // word: the first operand of ops 0xDD, 0xDE and 0xE0: the location in bits 0-8, the facing above it (C0/3AC3, 3AD4, 3ADB; C0/3B23, 3B34, 3B3B)
  TMP_FADE_OPERAND     = 0x01D9,   // op 0xF0's operand: the rate in the low nibble, the brightness in the high one (C0/3CD7, 3CE1, 3CF1)
  TMP_DRIFT_SPEED      = 0x01DB,   // word: op 0xE6's drift, for each FV_SCROLL_DRIFT its mask names (C0/3DFC, 3E16, 3E1F, 3E28)
  TMP_DRIFT_MASK       = 0x01D9,   // ...and that mask (C0/3E06, 3E10)
  TMP_CAPTION_RECORD   = 0x01D9,   // op 0x29: the caption asked for (C0/3EA2, 3EAD, 3EBB)
  TMP_CAPTION_COUNT    = 0x01DD,   // ...and how many the walk has passed (C0/3EB9, 3EBD, 3ECB)
  TMP_CAPTION_COL      = 0x01D9,   // word: the caption line's column, for its VRAM address and its length (C0/27F7, 2805, 2812, 2815)
  TMP_PLACE_TILE       = 0x01D9,   // the tile an object is put on, its column, then its row: together, the index in the property planes (C0/4B7F, 4B91, 4B9D; C0/4BDB, 4BF5, 4C01)
  TMP_PLACE_PRIO_HIGH  = 0x01D9,   // the priority from the tile's first plane, until FV_OBJ_PRIO + 1 takes it (C0/4BA9, 4BBA; C0/4C59, 4C6A; C0/4C95, 4CA6)
  TMP_SCHED_PERIOD     = 0x01D9,   // op 0x87: the new period, before the halted flag joins it (C0/487F, 4886)
};
// The scratch of the colour ops: 0x2E and 0x88 (an effect on some colours, or a run of colours in the script), 0xF1 (the
// fixed colour) and 0xFE (the four-cornered window).
enum {
  TMP_COLOR_EFFECT      = 0x01D9,   // the first operand: the effect in the high nibble, its own number in the low one (C0/4A56, 4A81; C0/489C, 4931)
  TMP_COLOR_RANGE       = 0x01D9,   // op 0x88's second operand: the record's byte 2 in the low nibble, the first colour in the high one (C0/494B, 4962; C0/49A1, 49C4)
  TMP_COLOR_NIBBLES     = 0x01DD,   // two nibbles, each doubled into a byte of the record (C0/4AA7, 4ABC; C0/49A8, 49D0)
  TMP_COLOR_NIBBLE      = 0x01D9,   // the nibble's other half while it is doubled (C0/4AC4, 4AD7; C0/49D8, 49EB)
  TMP_COLOR_PALETTE     = 0x01DB,   // op 0x88: the first colour of the object's palette (C0/4941, 4997, 4A03)
  TMP_COLOR_DEST        = 0x01DD,   // word: 2 * the colour the run goes to (C0/4AF2, 4B13; C0/4A11, 4A35)
  TMP_COLOR_SOURCE      = 0x01DB,   // word: the run's address in bank $7F, read again for the second copy (C0/4B0A, 4B1A; C0/4A2C, 4A3C)
  TMP_RUN_LAST_BYTE     = 0x01C1,   // word: a run in the script to copy, its length less one as MVN takes it (C0/4B01, 4B0D; C0/4A23, 4A2F; op 0x4E: C0/6865, 686F)
  TMP_COLDATA_PLANES    = 0x01D9,   // op 0xF1: the colour planes the fixed colour is for, its bits 5-7 (C0/3D14, 3D1A; 3D33)
  TMP_QUAD_FRAMES       = 0x01F4,   // op 0xFE: how many frames the window moves for, the divisor (C0/3F2C, 3F64)
  TMP_QUAD_START        = 0x01F0,   // word: the channel's start << 8 (C0/3F35, 3F45, 3F55)
  TMP_QUAD_CHAN_OFFSET  = 0x01F6,   // word: 2 * the channel (C0/3F37, 3F91, 3F9F)
  TMP_QUAD_CHANS_LEFT   = 0x01EE,   // the channels still to fill, from 8 (C0/3F3D, 3FA3)
};
// C0/CC3F-CC76: the pixel copy and its two copiers, by bit 14 of each tile word: C0/E534 (set: through $2180 and
// the bit-reversal table $C0:FD00, the horizontal flip) and C0/E687 (clear: direct, DB = $7F). CtBlitSeg: one staging
// run of `n` tiles from tile-word offset `wOff`, written at the arena base + `dOff`; `wIdx` = the run reads $0D80,X
// with the word $6D/$6E (the second run of a two-segment leg). anim_drain_cad9.md sec. 11.
typedef struct { int dOff; int wOff; int n; int wIdx; } CtBlitSeg;
// ...and what each record ($7F:4802 / $7F:4BC2, 8 bytes a piece, [its offset / 8]) holds: the object whose template or rebuild
// (the drain's, or C0/CB0A's after a fight) wrote it last, that object's `$0F01,X` then, and the piece. By the record, not by the
// reader: two enemies may stand in one slot (`$1700,X` equal), and a 12-piece sprite's records run over the next two sets
// (loc 145). by -1 = nobody has written it since the objects were set up. A 24-piece sprite (class 3) is not here: both
// writers leave it alone (C0/CAFF, C0/CB2F `CLC / RTS`), and the one that is its own, C0/E12A, stages frame 0 only.
typedef struct { int16_t by; uint8_t frame, piece; } CtRecordOf;

// move.c
void ctMoveVelAC69(uint8_t* r, const uint8_t* rom, int idx);
int ctArriveSnap305D(uint8_t* r, int idx);
int ctMoveStepA0(uint8_t* r, const uint8_t* rom, const uint8_t* script, int idx, int ip);
void ctMoveStepAnim5614(uint8_t* r, int idx);
// vm_menu_calls.c
int ctVmSoundPost(uint8_t* r);
int ctVmC2Gate(uint8_t* r, const uint8_t* rom, int romLen, int leaf, int y, int x, int* exitY);
int ctVmBitMask(const uint8_t* rom, int romLen, int off);
void ctVm39E1(uint8_t* r);
void ctVm39F4(uint8_t* r);
// obj_anim.c
void moveArriveAnim(uint8_t* r, int idx);
void ctAnimDispatchXY(uint8_t* r, const uint8_t* rom, int romLen, int x, int y, int ix);
void ct9E29Apply(uint8_t* r, int idx);
int romRead24(const uint8_t* r, const uint8_t* rom, int romLen, int bank, int addr);
int romRead24Flat(const uint8_t* r, const uint8_t* rom, int romLen, int a24);
void ctAnimBlit(uint8_t* r, const uint8_t* rom, int romLen, int idx, int rec, int recBank, const CtBlitSeg* seg);
int ctAnimRec(const uint8_t* r, int idx, int stride);
extern uint8_t g_ctAnimShown[64];
extern CtRecordOf g_ctRecord[128];
CtRecordOf* ctRecord(const uint8_t* r, int idx, int e);
void ctRecordsForget(void);
extern uint8_t g_ctAnimShownPrio[64][2], g_ctAnimShownOk[64];
void ctAnimTemplateTo(uint8_t* r, const uint8_t* rom, int romLen, int idx, int rec, int recBank, int pieces, int recOff, int e8Test, int jumpAt, int dst, int track);
// obj_draw.c
void ctOamEmit(uint8_t* r, int cls, int pieces, int instantiate);
int ctOamEmitClass3(uint8_t* r);
// obj_load.c
int ctLoaderTbl(const uint8_t* r, const uint8_t* rom, int romLen, int dp, int y, int wide);
int ctLoaderWalk(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int recBase, int stride);
int ctObjLoadS(uint8_t* r, const uint8_t* rom, int romLen, const uint8_t* script, int idx, int ip, int state);
int ctPcLoad(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int yIn);
void ctPcPlaceDefault(uint8_t* r, int idx);
// vm_ops_vars.c
int ctSnesDiv16(int dividend, int divisor);
// vm_ops_party.c
void ctVmTileAttr(uint8_t* r, int idx, int t);
void ctVmPcLoad(uint8_t* r, const uint8_t* rom, int romLen, int idx, int id, int yIn, CtHRet* hp);
// vm_ops_sound.c
int ctVmSoundPostHook(uint8_t* r, void* ctx);
// vm_ops_exit.c
int ctVmOp88Alloc(const uint8_t* r);
// room_caption.c
void vmVramDma(int word, const uint8_t* src, int bytes);
// room_bg.c
extern uint8_t* gBgW;
extern uint8_t gBgOut[FV_TILEMAP_STAGE_BYTES / 2];
extern uint8_t gBgCellOut;
extern uint8_t gBgKnownW[FV_TILEMAP_STAGE_BYTES / 2];
#endif
