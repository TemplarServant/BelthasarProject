// Port-side declarations the field host calls in ct_vm.c and scene.c, kept out of ct_vm.h / scene.h: main.c
// (the oracle, ct_oracle.exe) includes those two, and a change to them relinks the oracle and invalidates every state
// and cache keyed on it (tools/playthrough.py key_of, tools/ctlib/oracle_cache.py).
#ifndef CT_FIELD_VM_H
#define CT_FIELD_VM_H
#include <stdint.h>
#include "ct_vm.h"

int  CtSceneEntry0CHold(const CtScene* sc);      // before the tick: the main loop is inside C0/264F (C0/21E1's entry 0C) this frame
// A bank-$7F byte the PPU's HDMA reads while the picture drawn from the pass just run is shown ($7F:`off7f`: channel 4's
// TM / TS / TMW / TSW $7F:1520-1523, channel 0's BG1SC-BG4SC $7F:14F0-14F3, any table or data byte), as the next pass
// leaves it: CtSceneHdmaAheadFrame runs that pass (CtSceneTick) on a copy, once a field frame that ticked, before the
// picture; the live byte when no copy was taken or the pass does not change it.
void CtSceneHdmaAheadFrame(CtScene* sc);
int  CtVmHdmaAhead(const uint8_t* w128, int off7f);
// The circle C3/0077 last built into the buffer window 1's channel (HDMA 5) reads for this picture (ct_vm_window.c):
// 1 and its parameters -- centre, radius, the argument in A --, or 0 when the buffer is not as that build left it.
int  CtVmCircleAsked(const uint8_t* w128, int* cx, int* cy, int* r, int* arg);
// The same of the quad C3/0EFA built: 1, its corners (x, y four times) and $036A as it left it.
int  CtVmQuadAsked(const uint8_t* w128, int* x, int* y, int* foot);
extern struct CtWipeStory g_fieldWipeStory;   // the field's wipe as it was stepped (wipe.h; ct_vm_window.c)
const uint8_t* CtVmHdmaAheadBank(const uint8_t* w128);   // the whole bank $7F so (its +0 is $7F:0000)
int   CtFieldSceneSetBg2Lines(void* h, const int16_t* hofs, const int16_t* vofs, int narrow);   // BG2's scroll, a pair a line (HDMA channel 2); NULL = one scroll

// battle.c: the boot's timeline, for the field's picture of a fight's first frames.
// scene.c: the layers' tilemap sizes for CtFieldSceneSetRing -- size[L] = the BGnSC size bits as this frame's lines read
// them, NULL / -1: 64x32 (a 32-wide tilemap wraps every 256 pixels across). Returns 1 when one changed.
int  CtFieldSceneSetRingSize(void* h, const int* size);
int  CtFieldSceneCutFront(void* h, int x1);        // the widescreen's: BG1 ends at that map column; 1 = it changed
void CtFieldSceneSetRingWide(void* h, int on);     // the widescreen's: no cells that are only late at the screen's edge
struct CtBattleHost;
int  CtBattleFightNmiOn(const struct CtBattleHost* h);       // the fight's NMI installed (D1/F1B0, the third tick)
int  CtBattleBootSheetFrame(const struct CtBattleHost* h);   // the frame CC/E1B0 ships the fight's OBJ sheet to word $1800

// The field's work-RAM bytes by name (offsets into the $7E plane), as the ROM addresses them -- phase P1 of
// docs/DECOUPLING_PLAN.md, one byte at a time, as src/core/battle/battle_ram.h does for the battle.
enum {
  FV_DIRECT_PAGE        = 0x0100,   // the field's direct page: an instruction's $dp is this + dp
                                    // D = $0100 (C0/58AA PLD), read by the loaders (C0/456C LDA $71)
  // The party (C0/42B3 and siblings store the three slots' object indices, X = object * 2; bit 7 = empty).
  // The party's velocity ring (party_follower_ring.md sec. 2): 128 entries, the head pushed by C0/9E3F, a cursor per member.
  // ...its rows in the $7F plane, as offsets into the field's 128 KB image ($7F:xxxx = 0x10000 + xxxx), indexed by entry.
  // Per-object arrays, indexed by the object * 2.
  FV_RELOAD_LOCATION          = 0x010A,   // the reload record's location (word): the load copies $00 here (C0/0B86 `LDX $00 / STX $0A`), op DC overrides it (C0/3AF5-3AFE `AND #01FF / STA $0A`), the post-battle dispatch's outcome-2 arm re-enters from it (C0/02F9 `LDX $0A / STX $00`, BRL C0/005D)
  FV_RELOAD_TILE_X            = 0x010C,   // the reload record's tile X: C0/0B8A `LDX $02 / STX $0C` (word with the Y), op DC C0/3B02-3B06, read back C0/02ED `LDA $0C / STA $02`
  FV_RELOAD_TILE_Y            = 0x010D,   // the reload record's tile Y (the high byte of C0/0B8C's STX $0C): read back C0/02F1 `LDA $0D / STA $03`
  FV_RELOAD_FACING            = 0x010E,   // the reload record's arrival byte: C0/0B8E `LDA $04 / STA $0E`, op DC C0/3B0A-3B15 ((hi >> 1) & 0F, bit 7 TSB), read back C0/02F5 `LDA $0E / STA $04`
  FV_BRIGHT_FADE_TARGET       = 0x011B,   // the timed brightness fade's target 0..F: op F0 C0/3CE9 stores the operand's high nibble, C0/1F24 `LDA $19 / AND #0F / CMP $1B` steps $0119 toward it and at equality clears $0118 bit 1 (C0/1F55)
  FV_BRIGHT_FADE_RATE         = 0x011C,   // the timed brightness fade's rate: a step every $1C + 1 frames -- op F0 C0/3CDD stores the operand's low nibble, C0/1F35 / 1F47 `LDA $1C / STA $1D` reload the countdown
  FV_BRIGHT_FADE_COUNTDOWN    = 0x011D,   // the timed brightness fade's frame countdown: C0/1F2E / 1F40 `LDA $1D / BEQ / DEC $1D`, reloaded from $1C at 0; op F0 C0/3CDF arms it
  FV_COLDATA_TARGET           = 0x0122,   // the colour-math fade's target COLDATA value: op F1 C0/3D10 `STA $22` (E0 at C0/3D6D), C0/1F5A `LDA $21 / CMP $22` walks the shadow $0121 toward it and at equality clears $0118 bit 3 (C0/1F82)
  FV_COLDATA_FADE_RATE        = 0x0123,   // the colour-math fade's rate: a step every $23 + 1 frames -- op F1 C0/3D26 / 3D54 store the second operand (& 7F), C0/1F69 / 1F79 `LDA $23 / STA $24` reload the countdown
  FV_COLDATA_FADE_COUNTDOWN   = 0x0124,   // the colour-math fade's frame countdown: C0/1F62 / 1F72 `LDA $24 / BEQ / DEC $24`, reloaded from $23 at 0; op F1 C0/3D28 / 3D56 arms it
  FV_MENU_OP_OPERAND          = 0x0125,   // op C8's operand, the screen it asks for: C0/3765-3769 `LDA $7F2001,X / STA $25` beside $0117 bit 6; the main loop's launch reads it (C0/0CF2 `LDA $25 / BEQ / BMI / BIT #01`)
  FV_STRING_TABLE_PTR         = 0x012B,   // the dialogue string table's 24-bit address, low byte here, +2 the bank: op B8 C0/3559-356B stores its three operands to $2B / $2C / $2D; the load clears $2B/$2C (C0/0BF6) and the bank (C0/0BDA)
  FV_CAMERA_ALIGN_BUSY  = 0x0138,   // $38: non-zero while the camera aligns for a tile copy (C0/3002's early-out)
  FV_TILE_COPY_SRC            = 0x013E,   // the scripted tile copy's source corner, a map cell word: left here, +1 the top -- ops E4 / E5 `LDA $7F2001,X / STA $3E` 16-bit (C0/3D9B-3D9F, C0/3DC9); C0/AF4E's width / height are $40 - $3E and $41 - $3F (C0/AFB1-AFBD, B09A-B0A4)
  FV_TILE_COPY_SRC_END        = 0x0140,   // the scripted tile copy's source far corner: right here, +1 the bottom -- ops E4 / E5 `STA $40` 16-bit (C0/3DA3-3DA7, C0/3DD1)
  FV_TILE_COPY_DST            = 0x0142,   // the scripted tile copy's destination corner, a map cell word: left here, +1 the top -- ops E4 / E5 `STA $42` 16-bit (C0/3DAB-3DAF, C0/3DD9); C0/AFC9 / B0B5 take it as the write index
  FV_TILE_COPY_PLANE_MASK     = 0x0144,   // the scripted tile copy's plane mask: ops E4 / E5's last operand (C0/3DB5-3DB9, C0/3DE1 `STA $44`); C0/AF4E returns at once when 0 (AF4E-AF52) and tests a bit a plane, bits 6 / 7 the two merge planes (AFA7, B01D)
  FV_TILE_COPY_STYLE          = 0x0145,   // op E5's upload style, its mask & 7 (C0/3DE9 `AND #07 / STA $45`, the only writer): the main loop's service branches on it (C0/179A `LDA $45 / CMP #01`) and each style arm STZs it (C0/17B7, 17E0, 1809, 187D); the load clears it (C0/0BE0)
  FV_DMA_VRAM_ADDR            = 0x0148,   // the VRAM word address (word) of the field's DMA to VRAM: C0/2DC8 `LDX $48 / STX $2116`; the BG3 character load sets 5000 (C0/6E44 `STX $48`)
  FV_DMA_DMAP                 = 0x014A,   // the transfer mode of the field's DMA to VRAM: C0/2DD2 `LDA $4A / STA $4370` (DMAP7); 01 at C0/6E51
  FV_PAD_DECODED_EDGE_LATCH   = 0x0150,   // the script's latch of decoded new presses: the main loop ORs the decoded edge in a frame (C0/009C `LDA $00F6 / TSB $50`), ops 3B / 3C branch on a bit and consume it (C0/671A-6720, 6725-672E `TRB $50`); the load clears it with $0151 (C0/0C10, 16-bit)
  FV_PAD_RAW_EDGE_LATCH       = 0x0151,   // the script's latch of raw new presses: the main loop ORs $00F0 in a frame (C0/0097 `LDA $00F0 / TSB $51`), ops 3F-44 branch on a bit and consume it (C0/6733-6782 `LDA $51 / AND / TRB $51`)
  FV_DECISION_LAST_LINE       = 0x0165,   // the decision's last option line, operand2 & 3: ops C0 / C3 / C4 `AND #03 / STA $65` (C0/3689-368B); the cursor wraps between $64 and it (C0/1B1C `CMP $65`, 1B32 `LDA $65`)
  FV_DECISION_RESULT_LINE     = 0x0166,   // the confirmed decision line: C0/1AFE-1B06 `LDA $63 / ... / STA $66` on the confirm, read by the ops' completion arm into the object's result $7F0A80,X (C0/3663 `LDA $66`, 36CC, 3700)
  FV_RUNNER_OPS_LEFT          = 0x0167,   // the event runner's live op counter for the object's visit: C0/5A93 `LDA $68 / STA $67`, `DEC $67 / BNE` after each op that returns carry set (C0/5AB6)
  FV_RUNNER_OP_BUDGET         = 0x0168,   // the event runner's op budget a visit, the reload of $67 (C0/5A93 `LDA $68`); its only writer is the load's `LDA #05 / STA $68` (C0/0BCA)
  FV_RUNNER_RASTER_DEADLINE   = 0x0169,   // the event runner's raster deadline (word): C0/5A46-5A5F reads V from $213D and `CMP $69 / BCS ->5A90` ends the pass; the object init sets 0048 (C0/56A6 `LDX #0048 / STX $69`)
  FV_DRAIN_RASTER_DEADLINE    = 0x016B,   // the anim drain's raster deadline (word): C0/CA99 `CMP $6B / BCS` ends the drain pass; the object init sets 0078 (C0/56AB `LDX #0078 / STX $6B`), op 47 stores its operand to the low byte (C0/678A-678E)
  FV_SPRITE_HEAP_CURSOR = 0x0171,   // 16-bit: the $7F sprite heap's next free byte; C0/58D7 LDX #8000 / STX $71 under
  FV_OP82_LOAD_COUNT          = 0x0173,   // the count of op 82's sprite loads this location: C0/58DC `STZ $73` at the load, `INC $73` after each (C0/4665, 46D9); C0/463B / 4686 `LDA $73 / CMP #01 / BMI / BEQ` route the heap cursor to $29C8 (0), $29D4 (1) or $29E0
  FV_RUN_QUEUE_HEAD           = 0x0174,   // the event runner's linked queue head (object index x 2, bit 7 empty): C0/5A31-5A3D prepends the lead (`STA $80,X / STX $0174`), the load empties it (C0/58CD `LDA #80 / STA $74`)
  FV_RUN_QUEUE_TAIL           = 0x0175,   // the event runner's linked queue tail: C0/5A08-5A1B appends every other object (`CPX $0175`, `STA $0175`); 80 = empty (C0/58D1)
  FV_ANIM_QUEUE_HEAD          = 0x0176,   // the anim FIFO's head (object index x 2, bit 7 empty): the enqueue C0/C9D0-C9DB links at the front (`LDA $76 / STA $1081,X / STX $76`), the drain pops it (C0/CAA2 `LDA $76 / BMI`); 80 at the load (C0/58D3)
  FV_ANIM_QUEUE_TAIL          = 0x0177,   // the anim FIFO's tail: the enqueue C0/C9A6-C9C6 appends (`CPX $77`, `STA $77`), the drain's last-element test C0/CAA8 (head == tail); 80 at the load (C0/58D5)
  FV_ANIM_UPLOAD_CURSOR       = 0x0179,   // the anim upload queue's cursor, by 2 into the seven tables $0940-$09A0: the drain's C0/CA80 `STZ $79`, the object pass's C0/B107 `STZ $79`, the append C0/CC78-CCB4 (`INX / INX / STX $79`)
  FV_OAM_HIGH_CURSOR_MAIN     = 0x0181,   // the draw pass's write pointer (word) into the OAM high table for the main sprite group: C0/B27B `LDX #0907 / STX $81`, C0/B341-B34C `LDX $0181 / STA $0000,X / INX / STX $0181`
  FV_OAM_HIGH_UNREAD_MAIN     = 0x0183,   // (word) zeroed beside that pointer as the pass starts (C0/B283), as the next two are (B28D, B279): nothing reads them back
  FV_OAM_HIGH_CURSOR_GROUP_B  = 0x0185,   // the draw pass's OAM high-table write pointer (word) for group B: C0/B285 `LDX #091A / STX $85`, C0/B397-B3A2 `LDX $0185 / STA $0000,X / INX / STX $0185`
  FV_OAM_HIGH_UNREAD_GROUP_B  = 0x0187,   // (word) zeroed beside it (C0/B28D), never read back
  FV_OAM_HIGH_CURSOR_GROUP_C  = 0x0189,   // the draw pass's OAM high-table write pointer (word) for group C: C0/B271 `LDX #0901 / STX $89`, C0/B3BB-B3C6 `LDX $0189 / STA $0000,X / INX / STX $0189`
  FV_OAM_HIGH_UNREAD_GROUP_C  = 0x018B,   // (word) zeroed beside it (C0/B279), never read back
  FV_PC_OBJECT                = 0x018D,   // [char id] the object (index x 2) that holds each playable character, by character id 0..6; bit 7 = none here: op 80's chain `LDA $6D / STA $8D + id` (C0/4226-4268) and its seven one-byte siblings (C0/41E4..4214), the join reads it (C0/3933); the load fills 80 (C0/0C26-0C32)
  FV_JOINER_ANIMATES_FIRST    = 0x0178,   // a character that joins has its new pose drawn ahead of the queue: op 0xD3 asks (C0/392F-3931, 1), its slot's load arms it (C0/432E-4336, C0/43E1-43E9, 2, its anim timer 0), the anim queue takes it once (C0/C9E2-C9EA)
  FV_PARTY_LEAD         = 0x0197,   // $97: the lead's object index
  FV_PARTY_MEMBER2      = 0x0199,   // $99: the second member's (C0/A26B's LDY $99)
  FV_PARTY_MEMBER3      = 0x019B,   // $9B: the third member's (C0/A2CE's LDY $9B)
  FV_RING_HEAD          = 0x01AB,   // $AB: the lead's last entry; $AC / $AD (+1 / +2) the members' cursors
  FV_BIG_SPRITE_OBJ           = 0x01AE,   // the object (index x 2) whose 24-piece sprite op 0x83 staged, bit 7 none: C0/47DC `LDA $1201,X / AND #03 / CMP #03` -> C0/47E5 `LDX $6D / STX $AE / JSR C0/E12A`; 80 at the load (C0/0C46-0C4A); the menu return re-stages its picture, C0/020B `LDA $AE / BMI / TAX / STX $6D / JSR C0/E12A` (its only reader in bank C0)
  FV_GFX_PACKET_TABLE_BANK    = 0x01B1,   // the bank byte (E4) of the long pointer $AF -> $E4:2000, the graphics-packet pointer table, 3 bytes an entry (`LDA [$AF],Y` C0/467A, C0/4529); C0/0BBA `LDA #E4 / STA $B1`, the word from $E4:FFE0 (C0/0BFC)
  FV_FRAME_RECORD_TABLE_BANK  = 0x01B4,   // the bank byte (E4) of the long pointer $B2 -> $E4:2300, the animation frame-record pointer table, 3 bytes an entry (`[$B2],Y` -> $1380,X / $1300,X in the loaders C0/45A8..); C0/0BBA-0BC2 `STA $B4`
  FV_SEQ_BASE_TABLE_BANK      = 0x01B7,   // the bank byte (E4) of the long pointer $B5 -> $E4:2600, the sequence-base table, a word an entry (`[$B5],Y` -> $1500,X, the difference of two entries >> 2 -> $1480,X); C0/0BBA-0BC2 `STA $B7`
  FV_SPEED_TABLE_BANK         = 0x01BA,   // the bank byte (E4) of the long pointer $B8 -> $E4:2800, the speed-table base, a word an entry (`[$B8],Y` -> $1580,X); C0/0BBA-0BC2 `STA $BA`
  FV_AUTO_SCROLL_ON           = 0x01BC,   // op 0xF4's operand, the camera's auto-scroll enable: C0/3D8A `STA $BC` (0 also zeroes $1D4E / $1D4F), cleared by the load (C0/0BA4 STZ); while non-zero C0/91F8 `LDA $01BC / BEQ ->9238` derives the per-frame deltas $1D4E / $1D4F from $0400's bits 2 / 1 / 0 (C0/91FD-9236)
  FV_LOADER_REC_OFFSET        = 0x01BF,   // the sprite descriptor's record offset in the object loaders (word): id x 5 (PC C0/449E, NPC C0/45A3 `LDX $4216 / STX $BF`) or id x 10 (op 0x83, C0/46F5), re-read by `LDX $BF` before each field of $E4:F000 / F023 / F600. (Other bank-C0 code reuses DP $BF -- C0/6472, C0/8088 -- none of it in these sources.)
  FV_SCRIPT_IP_SPILL    = 0x01C7,   // $C7: an op's own IP, 16-bit (C0/3009 STY $C7)
  FV_PEEK_PTR                 = 0x01CD,   // ops 0x48 / 0x49's 24-bit source pointer, the three script bytes C0/67A4-67B6 store to $CD / $CE / $CF; C0/6792 / C0/67CA read `LDA [$CD]` into the local $7F0200,X. (C0/E12A / C0/80FC also build a pointer here -- frame_wiring.md l.2027 -- not in these sources.)
  FV_POKE_PTR                 = 0x01D0,   // ops 0x4A-0x4D's 24-bit destination pointer: the prologue C0/67E3 stores three script bytes to $D0 / $D1 / $D2 (C0/67E9, 67F0, 67F7) and the op writes through `[$D0]`. (C0/E12A stores its own $D0 / $D2, C0/E131-E146 -- not in these sources.)
  FV_ANIM_SHIFT         = 0x01DB,   // $DB: the anim index's X half (9F0A / 9FA3 STA $DB)
  FV_SCREEN_MODE_SUB    = 0x01DF,   // $DF: op 0xFF's sub-command (C0/3FB5 STA $DF), read back by its < $90 exit (3FDC)
  FV_ANIM_RUN           = 0x01E5,   // $E5: the run flag the anim arms clear (9E84 / 9ED1 / 9F20 / 9F6F STZ $E5)
  FV_TOUCH_LATCH        = 0x01EB,   // $EB: C0/881E's touch verdict, bit 7 = no hit
  FV_MOVE_TARGET_OBJ          = 0x01E9,   // the object a mover goes to, index x 2, a word: `STX $E9` (C0/5237, C0/544E), read by the last pixels' alignment (C0/30C5 `LDX $E9`)
  FV_HEADING                  = 0x01EE,   // the heading a mover's step is built from (00 right, 40 down, 80 left, C0 up): the script's (C0/4E99, 4EEA, 4F36) or C0/ABA2's (AC24), + 30 past a solid object (4FC7, 529D), a random one at a wall (AE30); C0/ACFD reads it (AD0B). The animation drain reuses the byte (CC0B)
  FV_HEADING_FROM_X           = 0x01F0,   // the X C0/ABA2 measures from (`SBC $F0`, C0/ABB0 / ABD3): the mover's own tile X $1801,X (C0/4F7F, 5147, 523E)
  FV_HEADING_FROM_Y           = 0x01F1,   // the Y C0/ABA2 measures from (`SBC $F1`, C0/ABA7): the mover's own tile Y $1881,X (C0/4F84, 514C, 5243)
  FV_HEADING_TARGET_X         = 0x01F2,   // the X of the point the heading builder C0/ABA2 measures to (`LDA $F2 / SEC / SBC $F0`, C0/ABAD / ABD0): a target object's tile X $1801,X (C0/5230, 52DB, 5373, 5447, 55B1) or the script's (C0/4D2A); the adjacency tests compare against it (C0/5256-5261). Every DP $F2 site in bank C0 is this one (33 sites, 4D2A-55DF and ABAD / ABD0)
  FV_HEADING_TARGET_Y         = 0x01F3,   // the Y of the point the heading builder C0/ABA2 measures to (`LDA $F3 / SEC / SBC $F1`, C0/ABA4): a target object's tile Y $1881,X (C0/5235, 52E0, 5378, 544C, 55B6) or the script's (C0/4D31); the adjacency tests compare against it (C0/5245-5250). (The tile streamers C0/80DD / 8560 / 8686 reuse DP $F3 -- not in these sources.)
  FV_HEADING_INDEX_LOW        = 0x01F4,   // word: the low five bits of the heading table's index (C0/AC0D `STA $F4`, AC19 `ORA $F4 / TAX`)
  FV_HEADING_DIST_LOW         = 0x01F6,   // the distance on the axis that gives those bits: X in the quadrants 00 and 80, Y in 40 and C0, where C0/ABA2 swaps the two (ABB4, ABC0, ABDA, ABE5)
  FV_HEADING_DIST_HIGH        = 0x01F7,   // the distance on the other axis, the index's high five bits (ABAB, ABC3, ABCE, ABE8)
  FV_CHEST_SFX_ID             = 0x01FB,   // the chest's sound id: C0/1BA7 `LDA $FB` -> $1E01 with command 19 (its one caller the chest arm C0/16EB); 65 from the load's init (C0/0C54-0C56)
  FV_DOOR_SFX_ID              = 0x01FC,   // the door's sound id: C0/1B90 `LDA $FC` -> $1E01 with command 19 (the five door handlers C0/0D92, 0E8F, 1040, 1212, 149D); 53 from the load's init (C0/0C50-0C52)
  FV_C3_DIRECT_PAGE           = 0x0300,   // bank C3's direct page in the wipe C3/01E4 (01EC `LDA #0300 / TCD`): its $50 is WIPE_MODE
  FV_QUAD_LINES_PTR           = 0x0350,   // C3/0EFA's line buffer, a long pointer ($0350-$0352): C0/2487 stores $17C8 / $1AC8 and 7F
  FV_QUAD_CORNERS             = 0x0360,   // [2 * corner] C3/0EFA's four corners, x then y: C0/244B-2480 stores the channels' high bytes
  FV_QUAD_FOOT                = 0x036A,   // the line C3/0EFA's empty ones below start on (word): the top of the first edge going up (C3/0F98 STA $6A)
  FV_WIPE_EDGE                = 0x013C,   // the window wipe's edge that moves: bit 0 set the window's right one, clear its left one (disasm/notes/field_window_wipe.md)
  FV_WIPE_MODE                = 0x0350,   // the window wipe's mode, 0 = no wipe running: op FF 92 / 94 store 1, FF 93 / 95 store 2 (C0/409A, after `LDA $0350 / BEQ` C0/4091 finds none running); C0/22D8 `LDA $0350 / BEQ` runs C3/01E4 on it each frame, whose 32nd call clears it (C3/023F); the op completes when it reads 0 (C0/4068)
  FV_WIPE_STEP                = 0x0351,   // the window wipe's step counter 0..1F: C0/4095 STZ $0351 at the arm, C3/01E4 `INC $51` a call (D = $0300, C3/0237) and clears it with the mode at 20; its bit 0 picks the table of the pair the step writes ($7F:17C8 odd / $18A8 even). The special sequences run C3/01E4 too (entry 3's 684A, the race's 3D72, `LDA $0351 / LSR A`)
  FV_WIPE_TABLE_PTR           = 0x0352,   // the long pointer to the wipe's HDMA table pair, $7F:17C8: C0/40A0 `LDX #17C8 / STX $0352`, C0/40A5 `LDA #7F / STA $0354`; C3/01E4 writes its working table at [$54:$52 + $1C0] and the steps at $52 / $52 + $E0
  FV_WIPE_RNG_PTR             = 0x0355,   // the window wipe's random bytes, a long pointer into the table C0:FE00: C3/0242-0248 stores C0 and FE, C3/024E the low byte, C3/02DD's draw; every byte read is the next low byte (`LDA [$55] / STA $55`)
  FV_ROCK_READY_BY_ACCESSORY  = 0x03F6,   // [accessory id AE..B2] the five rock-triple availability flags addressed by the accessory id: C2/8307 `TAY / LDA $03F6,Y / BEQ` with Y = AE..B2 only (C2/82FE-8304), and $03F6 + AE = $04A4 -- the same five bytes FF/F9AE writes as `$A4,X` (FV_ROCK_TRIPLE_READY); non-zero lets the worn rock set the triple's learned bit (C2/830C `LDA #80 / STA $27A9,Y`)
  FV_C2_WEAPON_ID_SPILL       = 0x041B,   // the equipped weapon's id as C2/F5ED spills it (word, the high byte 0): `LDA $2629,X / AND #00FF / STA $041B / TAX / LDA $CD6CEC,X` -- the index of the weapon's palette block in bank D1; run for each party seat by the gate's epilogue C2/834D
  FV_ROCK_SCAN_COMBO          = 0x04A0,   // FF/F958's loop index over the five rock triples: FF/F974 STZ $A0 (D = $0400), `LDX $A0`, FF/F9B0 `INC $A0 / LDA $A0 / CMP #05 / BCC`; 05 at rest
  FV_ROCK_SCAN_PREREQ_LEFT    = 0x04A1,   // FF/F958's countdown of a rock triple's three prerequisite techs: FF/F988 `LDA #03 / STA $A1`, FF/F9A8 `DEC $A1 / BNE`
  FV_ROCK_SCAN_TECH_BIT       = 0x04A2,   // FF/F958's prerequisite tech as a bit number (the 1-based id $CC2953,X - 1): FF/F990 `DEC A / STA $A2`, >> 3 the byte of $2837 and `LDA $A2 / AND #07` the bit of FF:F9BB
  FV_ROCK_ABSENT_MASK         = 0x04A3,   // the mask of the characters NOT in the roster: FF/F960 `LDA #FE / STA $A3`, then `TRB $A3` with FF:F9BB[id] for every $2980 slot 0..8 that holds one (FF/F964-F972); a rock triple whose member mask $CC2983,X meets it is skipped (FF/F97E `AND $A3 / BNE`)
  FV_ROCK_TRIPLE_READY        = 0x04A4,   // [combo 0..4] the five rock-triple availability flags $04A4-$04A8: FF/F978 `STZ $A4,X`, FF/F9AE `INC $A4,X` when no member is absent and the three prerequisite techs are learned; read by C2/8307 as `$03F6,Y` with Y = the accessory id AE..B2 (FV_ROCK_READY_BY_ACCESSORY) and by the battle (C1/DAC6, C1/DB51)
  FV_C2_GATE_ARG_Y            = 0x04C0,   // the party gate C2/8C36's Y argument (C2/8C44 `STY $C0`, D = $0400, 8-bit): the character id its party leaves work on -- the search C2/8CD9 `CMP $C0`, the place C2/8C95 `LDX $C0` / 8C9C `LDA $C0 / STA $2980,Y`, the equip's sheet C2/8D8F `LDA $C0 / STA $4202`; a leaf that takes no character (11, 12) leaves the caller's Y there
  FV_C2_GATE_RESULT           = 0x04C1,   // the party gate's answer: C2/8C4D `STA $C1` after the leaf `JSR ($8C5B,X)`, kept across the epilogue C2/834D and returned in A (C2/8C52 `LDA #00 / XBA / LDA $C1`); 00 found / FF not found for the searches, the count held for leaf 12
  FV_C2_FIND_LIMIT            = 0x04C2,   // how many entries of the party list the gate's search looks at, 9 or 3: C2/8CD1 `STA $C2`; the byte after the answer, which a leaf that ends 16-bit writes over (C2/8C4D)
  FV_C2_EQUIP_SHEET_PTR       = 0x04C3,   // the address of the character's sheet in the equip leaf C2/8D8F (word): $2600 + id x $50 -- C2/8DA9-8DB1 / 8DED-8DF5 `LDA $4216 / CLC / ADC #2600 / STA $C3`; the slot's address is `$C2894F,X + $C3` (C2/8DC4, 8DFF) and C2/8DDA / 8E18 `LDY $C3` hand it to C2/8D1C
  FV_C2_EQUIP_NEW_ITEM        = 0x04C5,   // the item the equip leaf C2/8D8F puts on, kept while $C9 carries the old one into the bag: C2/8D9F `LDA $C9 / STA $C5`, C2/8E0C `LDA $C5 / STA $C9 / STA $0000,X` before C2/87D5 takes it out of the bag
  FV_C2_ITEM_ID               = 0x04C9,   // the item id bank C2's bag routines work on: the party gate stores its X argument there (C2/8C46 `STX $C9`, D = $0400), leaf 12 counts it (C2/8E1E `LDA $C9` -> C2/87FA), the add C2/8791 / the take C2/87D5 `LDA $04C9`, the equip leaf swaps the old and new ids through it (C2/8E07, 8E0E); a leaf that takes no item leaves the caller's X there
  FV_C2_ITEM_QTY              = 0x04CB,   // how many of item $04C9 the bag add / take moves: C2/87C0 `LDA $2500,X / CLC / ADC $04CB` (capped at 63), C2/87E5 `SEC / SBC $04CB`; 1 from the equip leaf (C2/8D9B `LDA #01 / STA $CB`)
  FV_C2_ITEM_CLASS            = 0x04CC,   // the item's class as the classifier C2/8881 leaves it (word, the high byte 0): the first k with id < C2:88A8[k] -- 0 weapon, 1 armor, 2 helm, 3 accessory, 4 not gear (`TXA / STA $04CC / STZ $04CD`); the equip leaf indexes the sheet's slot table C2:894F by it (C2/8DE6 `LDX $CC / CPX #0004 / BCS`) and walks it 0..3 to empty the four slots (C2/8DA7 STZ $CC, 8DD0 INC $CC)
  FV_C2_ITEM_CLASS_INDEX      = 0x04CE,   // the item's index inside its class (word, the high byte 0): id - C2:88A7[class], C2/8892 `SEC / SBC $C288A7,X / STA $04CE / STZ $04CF`; the menu's locators multiply it (C2/88AD, C2/B0AE `LDX $04CE`)
  FV_GFX_SLOT_SPRITE_ID       = 0x0920,   // [slot] the sprite-graphics cache's id table, 16 slots: the sprite ids already loaded in this location, FF = free -- C0/5C90 `LDA $E3 / CMP $0920,X` (a hit returns the owner $0930,X), a miss claims the first FF slot (C0/5CA5 `CMP $0920,X`, C0/5CB6 `LDA $E3 / STA $0920,X`). The field's meaning: the overworld's $0920 is its CGRAM shadow (WR_CGRAM_SHADOW), which these sources do not index
  FV_OBJ_SCREEN_X             = 0x0A00,   // [2 * obj] the object's screen X (word, 9 bits, bit 8 forced on a borrow): C0/AB45 stores ($1800,X >> 4) - camera at AB87; read by the OAM emitters C0/B798 and C0/C74C
  FV_OBJ_SCREEN_Y             = 0x0A80,   // [2 * obj] the object's screen Y (word, 9 bits): C0/AB45 stores it at AB9C; C0/B78F / C743 read it & $01FF; its low byte >> 1 & FE is the draw-list bucket (C0/A998, A9D6)
  FV_OBJ_SLOT_OWNER           = 0x0B88,   // [slot] the 30 OBJ (VRAM / template) slots' owners $0B88-$0BA5: bit 7 = free, else the owning object index: C0/6F79 frees all, C0/6FBA claims one (class 0, $19 down to 1), C0/7008 a consecutive pair ($0C..$16), C0/47A9 claims by operand (op 0x83), C0/7065 releases
  FV_ARENA_OWNER              = 0x0BC0,   // [slot] the tile-staging arena's owner table (byte-strided; C0/E935 fills eight with 80, the claims scan four): bit 7 = free, else the owning object index; C0/E952 / E97A / E9AA claim 1 / 2 / 3 consecutive 512-byte slots of $7F:3800.., C0/E9EB.. / EA44 release
  FV_CAPTION_CURSOR           = 0x0BE1,   // word: the caption reader's cursor into the ASCII credits table $FD:A000: op 0x29 points it at record N (C0/3ECF STX $0BE1), C0/27B5 `LDX $0BE1` reads from it and C0/27EB stores it back advanced
  FV_CAPTION_COLUMN           = 0x0BE3,   // the caption line's BG3 column: op 0x2F's first operand (C0/3F14-3F18); C0/27EF `LDA $0BE3 / AND #001F` builds the VRAM word from it
  FV_CAPTION_ROW              = 0x0BE4,   // the caption line's BG3 row: op 0x2F's second operand (C0/3F1C-3F20); C0/27F9 `LDA $0BE4 / AND #003F / ASL x5` into the VRAM word, INC a line (C0/27E7, 281C)
  FV_CAPTION_VRAM_ADDR        = 0x0BE5,   // word: the caption line's VRAM word address (row * 32 + column + $7000, C0/280B STA $0BE5): the NMI's C0/EC77 `$2116 = $0BE5` uploads $7E:D800 there
  FV_CAPTION_UPLOAD_LEN       = 0x0BE7,   // word: the caption upload's byte count, from the column to the row's end ($40 - 2 * column, C0/280E-2817 STA $0BE7): the DMA's DAS in C0/EC97
  FV_OBJ_PRIO           = 0x0C00,   // [2 * obj] how the object stands to the layers, bits 4-5 its OBJ priority: the figure\'s top half
  FV_OBJ_PRIO_BOTTOM    = 0x0C01,   // [2 * obj] ...and its bottom half
  FV_OBJ_TILE_BASE            = 0x0D00,   // [2 * obj] word: the object's OBJ tile base from its slot, ((slot & FE) << 4) | ((slot & 1) << 3) (C0/6FEB / 7036, op 0x83's C0/47C6, the PC loader's C0/42CC): the upload's VRAM address ($0D00,X & $1FF) << 4 (C0/CC7C), the template's tile ($0D00,Y & FF) + e*2 (C0/CD2E); low byte == $68 picks class 2's staging arm
  FV_OBJ_ARENA_BASE           = 0x0D80,   // [2 * obj] word: the object's tile-staging arena base in bank $7F, $3800 + slot * $200 (C0/E95E-E96C STA $0D80,X; $3800 by C0/E140): the blit's destination (C0/CC1B) and the upload's pair-A source (C0/CC94)
  FV_DRAW_BUCKET_HEAD         = 0x0E00,   // [bucket] the draw list's bucket heads, one per even bucket 0..$7E (bucket = ($0A80,X >> 1) & FE): the first object index, 80 = empty; C0/B204 fills the page with 80, C0/A9DD-AA00 link at the head, the draw pass walks from $7E down (C0/B2A8 LDA $0E00,Y)
  FV_OBJ_DRAW_UNLINKED        = 0x0E01,   // [2 * obj] the object's out-of-the-draw-list flag, bit 7 set = unlinked: C0/A98E `BMI` (already out), C0/A9D1 refuses to link unless negative; STZ on a link (A9E6 / AA03), 80 on an unlink (A9C9)
  FV_OBJ_DRAW_PREV            = 0x0E80,   // [2 * obj] the object's previous link in its draw-list bucket, 80 = none (it is the head): C0/A993 reads it, A9BE / A9F6 set a neighbour's, A9C3 / A9EB clear it
  FV_OBJ_DRAW_NEXT            = 0x0E81,   // [2 * obj] the object's next link in its draw-list bucket, 80 = none: the draw pass follows it (C0/B2B4 LDA $0E81,X), C0/A99F / A9B6-A9B9 / A9FA maintain it
  FV_OBJ_ACTIVE               = 0x0F00,   // [2 * obj] the object's activation latch, 80 = active (in the party / shown and inside the camera window), 0 not: C0/A88D's verdict (A8F2 STA / A915 STZ); the drain C0/CAE9, the collision scans C0/5B99 and C0/6635 skip a 0
  FV_OBJ_FRAME                = 0x0F01,   // [2 * obj] the object's committed animation frame (the frame its staged tiles show), FF = none: the drain's commit C0/CC12-CC14 (CF32, D29E) behind the equality guard CC04; the frame record = $1380,X + $0F01,X * stride (C0/CC17); FF from C0/A7E9 and op 0x8E
  FV_OBJ_PRIO_MODE            = 0x0F80,   // [2 * obj] the object's priority / OAM-group byte, op 0x8E's operand (C0/4C7C STA $0F80,X; 80 at the load C0/585E): bit 7 = priorities follow the tile planes (C0/ADB4, 4B98, 4BFC), else its nibbles are the fixed pair; bits 2-3 the draw group (C0/B334 AND #0C)
  FV_OBJ_PAL_PREV             = 0x0B00,   // [2 * obj] the object that held the object's palette slot before it (index x 2), 80 = none: the slots' sharers are a chain, the newest its owner ($0B80). Claimed 80 (C0/72CD), shared = the old owner (C0/7202), relinked when one leaves (C0/7357-7390)
  FV_OBJ_PAL_NEXT             = 0x0B01,   // [2 * obj] the object that joined the same palette slot after it (index x 2), 80 = none, i.e. it is the newest (C0/72D0, C0/7207; C0/7352 `LDA $0B01,X / BPL` parts the two cases)
  FV_OBJ_PALETTE              = 0x0F81,   // [2 * obj] the object's OBJ palette bits (palette slot * 2, the OAM attribute's bits 1-3): op 0x33's C0/3723 STA $0F81,X; ORed into every OAM attribute (C0/CD47), the CGRAM row $0F81,X * 8 + $80 (op 0x88, C0/49F8); 0 at the load (C0/585E-5872)
  FV_OBJ_SCHED_PERIOD         = 0x1000,   // [2 * obj] the object's scheduler period (op 0x87, C0/4888: operand + 1; 04 at the load C0/5772), bit 7 = paused (op 0x0B C0/6269 sets, C0/6282 clears; the invokes skip on it, C0/6131 / 61B9); the movers reload the step ticket from it (C0/517C LDA $1000,X / STA $1A01,X)
  FV_OBJ_SCHED_COUNTDOWN      = 0x1001,   // [2 * obj] the object's live scheduler countdown: the queue build C0/59F0 leaves an object out until it expires; op 0x87 restarts it with the period (C0/488B), the invokes zero it so the target is eligible at once (C0/31AA, 3301, 5B15)
  FV_OBJ_RUN_QUEUE_NEXT       = 0x1080,   // [2 * obj] the object's next link in the event runner's queue (head $74, tail $75), negative = not linked: C0/5A0D `LDA $80,X / BPL` (already queued), the runner C0/5A66 follows it; 80 at the load (C0/578A)
  FV_OBJ_ANIM_QUEUE_NEXT      = 0x1081,   // [2 * obj] the object's next link in the anim drain's FIFO (head $76, tail $77), >= 80 = none: C0/C9AE `LDA $1081,X / BPL` (already linked), C9BA / C9D8 append / prepend, the drain's pop C0/CAB3-CAD3; 80 at the load (C0/578A-579C)
  FV_OBJ_STATE          = 0x1100,   // the move state: 0 lead, 1 / 2 followers, 3+ scripted, bit 7 not in the party
  FV_OBJ_LOAD_ID              = 0x1101,   // [2 * obj] the id the object was loaded with: the PC id (C0/426A's arms store $D9, 4295 / 42B0), the NPC sprite id (C0/4562 STA $1101,X) or the enemy id (op 0x83); C0/394E compares the party objects' with an operand (LDA $1101,X / CMP $D9)
  FV_OBJ_IP             = 0x1180,   // $1180,X: the object's script IP (16-bit, counted from $7F:2001)
  FV_OBJ_GFX_BANK             = 0x1200,   // [2 * obj] the bank of the object's sprite sheet: 7F from the loader's prologue (C0/4579), the graphics table's bank for a monster id >= F8 (C0/4861) / C0/4534; the blit's $CF (C0/CEF5 LDA $1200,X / STA $CF, E12A)
  FV_OBJ_CLASS                = 0x1201,   // [2 * obj] the sprite descriptor's byte 4, the class byte (C0/4615 / 476A): & 3 = the piece-count class (0: 4 pieces, 1: 8, 2: 12, 3: 24) that picks the drain's arm (C0/CAEE), the slot scan (C0/6FBD) and the OAM emitter (C0/B703)
  FV_OBJ_GFX_ADDR             = 0x1280,   // [2 * obj] word: the address of the object's decompressed sprite sheet in its bank: the heap cursor $71 at the load (C0/456A), a sharer copies its owner's (C0/4631, 478F); the blit's $CD (C0/CEF5 LDA $1280,X)
  FV_OBJ_ASM_BANK             = 0x1300,   // [2 * obj] the bank of the object's sprite-assembly (frame record) table (C0/45C4, 470C-4715): the frame record is $1300,X : $1380,X + frame * stride (C0/CC17)
  FV_OBJ_STATIC_FRAME         = 0x1301,   // [2 * obj] the frame held in anim mode 3: op 0xAC's operand (C0/2F73-2F79 STA $1301,X); C0/CBF2 returns it when $1780,X == 3
  FV_OBJ_ASM_ADDR             = 0x1380,   // [2 * obj] word: the base of the object's sprite-assembly (frame record) table in bank $1300,X (C0/45A3.. field +1 of the descriptor, 470C-4715); record = base + $0F01,X * $28 / $50 / $78
  FV_OBJ_PAL_OFFSET           = 0x1400,   // [2 * obj] word: the object's palette record offset in bank $E4, descriptor byte 2 * 24 (C0/45E5, 471A-4734): the CGRAM upload's source (op 0x33's C0/3738 LDA $1400,X, op 0x88's restore tail)
  FV_OBJ_ANIM_FACING_STRIDE   = 0x1480,   // [2 * obj] word: the anim set's per-facing stride, (table[i + 1] - table[i]) >> 2, derived by the loader (C0/4590's field +3, 473B-475D): C0/CB3D-CB6E add it x1 / x2 / x3 by the facing to the sequence base $1500,X
  FV_OBJ_ANIM_SEQ_BASE        = 0x1500,   // [2 * obj] word: the base of the object's animation frame-sequence table ([$B5],Y at the load, C0/4590's field +3): C0/CB3A's lookup = base + facing * $1480,X + modifier * 4 + phase
  FV_OBJ_ANIM_DUR_BASE        = 0x1580,   // [2 * obj] word: the base of the object's animation duration table in bank $E4 ([$B8],Y at the load): C0/CA23 `ADC $1580,X / STA $C1` picks the frame's hold time
  FV_OBJ_FACING         = 0x1600,
  FV_OBJ_ANIM_TIMER     = 0x1601,
  FV_OBJ_ANIM_MODE      = 0x1680,
  FV_OBJ_ANIM_PHASE     = 0x1681,
  FV_OBJ_TEMPLATE_OFFSET      = 0x1700,   // [2 * obj] word: the object's OAM record offset, slot << 5 (C0/6FF7-6FFC, 7042-7047, op 0x83's 47CF-47D6): its staged records at $7F:4802 + $1700,X and the live ones at $7F:4BC0 + $1700,X (C0/CCB8, B7A0, C752)
  FV_OBJ_ANIM_PLAY            = 0x1780,   // [2 * obj] the animation's play mode: 0 / 1 the looping modes (modifier $1680,X), 2 a once-anim (id $1781,X: op 0xAB's arm C0/2ED8-2F00), 3 a static frame ($1301,X: op 0xAC C0/2F71); C0/CBF2 / CB8D / CA09 select on it, C0/5616-562D and 2EB4 reset it
  FV_OBJ_ANIM_ONCE_ID         = 0x1781,   // [2 * obj] the once-anim's id, the modifier modes >= 2 read (C0/CA13 LDA $1781,X, CB8D): op 0xAB's arm stores it (C0/2EE0) and parks while the same id runs (2EA7 CMP $1781,X)
  FV_OBJ_VEL_X          = 0x1900,   // the velocity C0/A810's integrate adds (12.4); Y at FV_OBJ_VEL_Y
  FV_OBJ_VEL_Y          = 0x1980,
  FV_OBJ_TILE_X               = 0x1801,   // [2 * obj] the column of 16-pixel cells the object stands in: the high byte of its X (MR_FIELD_OBJ_X)
  FV_OBJ_TILE_Y               = 0x1881,   // [2 * obj] ...and the row: the high byte of its Y (MR_FIELD_OBJ_Y)
  FV_OBJ_SPEED                = 0x1A00,   // [2 * obj] the object's move speed: op 0x89's operand (C0/4B51 STA $1A00,X), op 0x8A's from $7F:0200 (C0/4B6D); 10 at the load (C0/57FE); the velocity builders multiply by it (C0/AC71, AD05 -> $4202)
  FV_OBJ_STEP_TICKET    = 0x1A01,   // C0/3040 / 3030 / 3020 arm it; C0/AB06 tests it
  FV_OBJ_LEG_ARMED            = 0x1A80,   // [2 * obj] non-zero while a scripted move leg (ops 0x92 / 0x98 / 0x99, 0x7A) is in flight: armed by the op (C0/4E1B), cleared when its ticket is spent (C0/4D15, 5359, 53B8) and by every invoke (C0/6031, 6196, 60FA, 31A4 STZ $1A80,X)
  FV_OBJ_VISIBLE              = 0x1A81,   // [2 * obj] the object's visibility byte: 01 shown (op 0x90 C0/4CD5, 0x7C), 00 hidden (0x91, 0x7D), 80 (0x7E), all through C0/4CD9 STA $1A81,X; C0/A894 and the drain C0/CAE2 reject 0 or bit 7
  FV_OBJ_SOLID                = 0x1B01,   // [2 * obj] the object's solidity byte: op 0x84's operand (C0/4869-486F), 01 from the loaders (C0/459C, 42AB, 447D, 46EF); bit 0 = solid in the actor-collision scan (C0/5BDB), bit 1 = shoved when touched (C0/5D68)
  FV_OBJ_ARC_ARMED            = 0x1B80,   // [2 * obj] non-zero while op 0x7A's jump arc runs (C0/4E1E = 1, STZ at 4D18): both integrators open with `LDA $1B80,X / BEQ` (C0/AA09, AAFF) and take the plain 16-bit add C0/AAC7 when it is set
  FV_OBJ_ARC_GRAVITY          = 0x1B81,   // [2 * obj] the jump arc's gravity, op 0x7A's third operand (C0/4D87 / 4DDA / 4E01): C0/AAC7 adds it to the 8-bit $1980,X every frame, the carry into $1981,X
  FV_OBJ_LEVEL          = 0x1C00,   // $1C00,X: the running function's level, 0 most urgent, 7 idle (C0/5F74)
  FV_OBJ_CALL_BUSY            = 0x1C01,   // [2 * obj] the object's busy flag for other objects' calls: op 0x08 sets 01 (C0/6240-6244), op 0x09 clears (C0/624B-624F); op 0x02 skips on it (C0/5FC3), op 0x04 and the C0/608B call park (C0/6127, 608B -> 6106), the touch invokes refuse (C0/3154, 5AC7)
  FV_OBJ_COLLISION_FLAGS      = 0x1C80,   // [2 * obj] the object's collision gate byte, op 0x0D's operand (C0/6295-629F; 03 at the load C0/5846, 00 for the in-party PC C0/42A1): bit 0 = collides with the map (C0/ADA1 BIT #01), bit 1 = collides with solid objects (C0/5BA0 BIT #02)
  FV_OBJ_SNAP_FLAGS           = 0x1C81,   // [2 * obj] the object's move-snap byte, op 0x0E's operand (C0/62A4): bit 0 = snap to the tile's centre on arrival (C0/4F90 / 515F / 51DF BIT #01 -> C0/305D), bit 1 = the move-toward-an-object snap (C0/526A BIT #02 -> C0/30B3)
  FV_CAM_SEEK_STATE           = 0x1D00,   // op 0xE7's camera seek state: 0 idle, 1 seeking (C0/3E54 INC at the arm, the op parks on it at 3E36), 2 arrived (C0/91EC), back to 0 by the op (C0/3E38 STZ)
  FV_CAM_SEEK_ARRIVED         = 0x1D01,   // the camera seek's axis-arrived bits, 1 = X, 2 = Y (C0/91B0-91EC TSB); both set -> $1D00 = 2 and this byte 0
  FV_CAM_SEEK_TARGET_X        = 0x1D02,   // the camera seek's target left edge in 8-px chips, op 0xE7's first operand doubled (C0/3E43-3E48): C0/91B0 compares it with $1D0A
  FV_CAM_SEEK_TARGET_Y        = 0x1D03,   // the camera seek's target top edge in 8-px chips, op 0xE7's second operand doubled (C0/3E4C-3E51): C0/91CE compares it with $1D0E
  FV_BG2_HALF_CAM_LEFT        = 0x1D12,   // BG2's own streamer window in the half-camera mode ($0BC9 bit 7), left edge: ($1D0A >> 1) & FE (C0/74B1-74B6 STA $12)
  FV_BG2_HALF_CAM_RIGHT       = 0x1D14,   // the half-camera window's right edge = $1D12 + $20 (C0/74B8-74BB STA $14)
  FV_BG2_HALF_CAM_TOP         = 0x1D16,   // the half-camera window's top edge = $1D0E >> 1 (C0/74BD-74C0 STA $16)
  FV_BG2_HALF_CAM_BOTTOM      = 0x1D18,   // the half-camera window's bottom edge = $1D16 + $1C (C0/74C2-74C5 STA $18)
  FV_SCROLL_DRIFT             = 0x1D24,   // [2 * layer + axis] op 0xE6's per-frame scroll drift $1D24..$1D29 (BG1 = the camera X, Y, BG2 X, Y, BG3 X, Y), signed 1/16 px: C0/3E18 / 3E21 / 3E2A STY by the mask's bits 0 / 1 / 2, added into the fractions by C0/9238-92C8, zeroed when $1D4D runs out (C0/93CC-93DE). In a fight the bytes are inside BR_FOOT_Y
  FV_LEAD_PREADJ_X      = 0x1D2C,   // the lead's pre-adjust pair (C0/881E), X then Y at +1
  FV_LEAD_VEL_X         = 0x1D32,   // the lead's velocity this frame (C0/881E), X then Y at +1
  FV_LEAD_SHAPE         = 0x1D34,   // the lead's step shape (bit 2: the stair walk)
  FV_LAYER_OWN_SPEED          = 0x1D37,   // [2 * (layer - 1) + axis] BG2's and BG3's own scroll speed $1D37..$1D3A (BG2 X, Y, BG3 X, Y), signed 4.4 a frame, from the map header's bytes 2 / 3 at the load (C0/A385-A4FB); C0/9252-92C8 adds it into the layer's fraction; op 0x29 zeroes BG3's pair (C0/3E8D / 3E90 STZ). In a fight the bytes are inside BR_FOOT_Y
  FV_SCROLL_DRIFT_FRAMES      = 0x1D4D,   // op 0xE6's duration: the frames the drift $1D24..$1D29 still runs, 0 = until told (C0/3E0D STA $1D4D from the op's fifth byte; C0/93CC-93DE `LDA $4D / BEQ / DEC $4D / BNE / STZ $24..$29`)
  FV_AUTO_SCROLL_DELTA        = 0x1D4E,   // [axis] the auto-scroll's per-frame delta X, Y at +1, signed 1/16 px: C0/91FD-9236 derives the pair from $0400 while $01BC is set (parked per axis at chip 0, C0/922C), C0/9238 adds it into the camera's fraction; op 0xF4 with operand 0 zeroes both (C0/3D8E / 3D91)
  FV_EDGE_CROSS_DOWN          = 0x1D74,   // this frame's 8-px crossings downward, the edge streamer's request: 1 BG1 (C0/94AD stores it), bit 1 BG2 / bit 2 BG3 (TSB, C0/9579 / 9721); zeroed at C0/93E1's head; C0/985F builds the rows on it
  FV_EDGE_CROSS_UP            = 0x1D75,   // this frame's 8-px crossings upward: 1 BG1 (C0/94DF), bit 1 BG2 / bit 2 BG3 (TSB, C0/95AF / 975F); zeroed at C0/93E1's head; C0/98C1 builds the rows on it
  FV_EDGE_CROSS_RIGHT         = 0x1D76,   // this frame's 8-px crossings to the right: 1 BG1 (C0/944B), bit 1 BG2 (C0/9529 `LDA #02 / TSB $76`) / bit 2 BG3 (C0/96D1); zeroed at C0/93E1's head; C0/979B builds the columns on it
  FV_EDGE_CROSS_LEFT          = 0x1D77,   // this frame's 8-px crossings to the left: 1 BG1 (C0/947D), bit 1 BG2 / bit 2 BG3 (TSB, C0/9545 / 96ED); zeroed at C0/93E1's head; C0/97FD builds the columns on it
  FV_CAM_STEPS_Y              = 0x1D89,   // the lines the camera went down since the entry (word, signed; field_camera_unification.md): C0/94AD / 94DF step it, C0/AB45 takes its low 3 bits for the objects' screen Y
  FV_BG2_PHASE_X              = 0x1D94,   // BG2's X phase (0..15; 0..31 in the half-camera mode C0/95E3): C0/950F / 9545 step it a pixel and flag $1D76 / $1D77 at the 07 / 0F crossings
  FV_BG3_PHASE_X              = 0x1D95,   // BG3's X phase (0..15): C0/96B7 / 96ED step it a pixel and flag $1D76 / $1D77 at the 07 / 0F crossings
  FV_BG2_PHASE_Y              = 0x1D97,   // BG2's Y phase (0..15; 0..31 in the half-camera mode C0/964D): C0/9579 / 95AF step it a pixel and flag $1D74 / $1D75 at the crossings
  FV_BG3_PHASE_Y              = 0x1D98,   // BG3's Y phase (0..15): C0/9721 / 975F step it a pixel (`LDA $98 / CMP #0F`) and flag $1D74 / $1D75 at the crossings
  FV_C1_GATE_ARG              = 0xAEF7,   // the C1 call gate's argument (word), the item id or the gold amount Y brings: each leaf's first instruction is STY $AEF7 (C1/CFE9, C1/D005, C1/D056, C1/D086, C1/D0A2, C1/D0ED); the item leaves compare its low byte (C1/CFF7, C1/D029 CMP $AEF7), the gold leaves the word (C1/D091 CPX $AEF7)
  FV_ADD_ITEM_FREE_SLOT       = 0xAEF9,   // AddItem's first free inventory slot, a word: C1/D010 `STX $AEF9` (0), D020 the slot found, D034 `LDX $AEF9` where the new item goes
  FV_SUB_GOLD_LOW_LEFT        = 0xAEF9,   // SubGold's difference, the gold's low word less the price, before the borrow is looked at: C1/D0FE `STA $AEF9`
  FV_ADD_ITEM_FREE_FOUND      = 0xAEFB,   // AddItem's latch, 1 once the walk has taken its first free inventory slot into $AEF9: C1/D013 STZ $AEFB, C1/D01B `LDA $AEFB / BNE` skips later free slots, C1/D023 INC $AEFB
  FV_TILEMAP_STAGE            = 0xC800,   // [0x800 * layer + byte] the field's tilemap staging buffers $7E:C800 / $D000 / $D800 (BG1 / BG2 / BG3), tilemap words: a layer's whole build (C0/75E9 / 78EC / 7CB5) goes to $C800 and the NMI DMAs $0800 bytes of it (C0/EAD8-EB43, C0/7F62); the edge rows go to each layer's buffer and the columns to +$80 (C0/8243.., C0/8345..); the caption plane zeroes $C800-$CFFF (C0/75A0) and uploads it to BG3 (C0/7F58 / 7F5D). A fight uses the same RAM for its own (BR_WINDOW_REG_STAGE $C861 ..)
  FV_TILEMAP_STAGE_BYTES      = 0x1800,   // the size of those three buffers, $7E:C800-$DFFF
  FV_MAP_CELLS_BYTES          = 0x5000,   // the size of $7E:3000-$7FFF, which holds the location's map cells (C0/A33B)
  FV_LOCAL_VARS               = 0x10200,   // [2 * var] the location's local variables $7F:0200, a word a variable (the ops index it with the operand doubled): C0/37DD / C0/5566 / C0/4B67 `LDA $7F0200,X`, C0/381E / C0/65CE STA; op 0x8C reads two of them (C0/4BD2, C0/4BEC), C0/3BB1-3BF2 four
  FV_CALL_SAVE          = 0x10580,  // $7F:0580: the saved IPs, a $80-byte row per level, indexed by X (C0/6005)
  FV_CALL_LATCH         = 0x10980,  // $7F:0980,X: op 04/07's wait latch, 1 while its call runs (C0/6109 / 61A0 / 61D8)
  FV_OBJ_TEXTBOX_LATCH        = 0x10A00,   // [2 * obj] the object's textbox latch $7F:0A00,X: ops 0xBB / 0xC1 / 0xC2 set 1 when they post the box (C0/3586-3588) and take the completion arm on it, clearing it (C0/3580, C0/35A7-35A9); the decision ops 0xC0 / C3 / C4 the same (C0/3653-365F); C0/A910 cancels an off-camera speaker's box on it
  FV_OBJ_WAIT_COUNT           = 0x10A01,   // [2 * obj] the object's wait counter $7F:0A01,X, the visits a wait op has counted: op 0xAD against its operand (C0/2F9E CMP $7F0A01,X; INC C0/2FBF, zero C0/2FB1 / 2FA8), ops 0xB9 / BA / BC / BD against 4 / 8 / $10 / $20 (C0/2FD6-2FF6); the object's, not the op's
  FV_OBJ_RESULT               = 0x10A80,   // [2 * obj] the object's result word $7F:0A80,X: op 0x19 stores a variable there (C0/655E STA $7F0A80,X, 16-bit), a decision box its choice (C0/3663 `LDA $66` / C0/3665, 8-bit), op 0x1A branches on its low byte (C0/656A)
  FV_OBJ_STEP_FREE            = 0x10B00,   // [2 * obj] the step's free-integrate latch $7F:0B00,X: the step issue arms it with the ticket (C0/4FD2 `LDA $1000,X / STA $1A01,X / STA $7F0B00,X`; 1 from C0/3124 / 313A / 314E, 80 from C0/4EA8 / 4EFA); the mover C0/AA1B: positive = integrate freely this frame and zero it (C0/AA23-AA25), 0 = the tile-edge clamp (C0/AA7E), bit 7 = free on every frame
  FV_OBJ_ANIM_OP_STATE        = 0x10B01,   // [2 * obj] ops 0xAB / 0xB7's state $7F:0B01,X, the arm selector C0/2E9C: 0 arm (-> 2, C0/2ED8-2F00; 0xB7 stores its loop count + 1, C0/2F63-2F6A), 1 complete (C0/2EB4 clears it), else parked; the drain's legs count it down to 1 (C0/CA4F-CA69, C0/CBA4-CBB0), C0/A934 puts 2 back for an off-camera object
  FV_OBJ_PAL_ROTATE_REF       = 0x10B80,   // [2 * obj] the object's reference to its palette-rotate record $7F:0B80,X (word), op 0x88: the rotate arm stores the record's slot (C0/492B), `88 00` frees the record it names unless it is negative (C0/48C4 / 48C8 BMI) and stores FFFF (C0/48CB / 48CE); 0 after a load (C0/58BC)
  FV_RING_VEL_X         = 0x10C00,  // $7F0C00: the velocity, X (Y at FV_RING_VEL_Y)
  FV_RING_VEL_Y         = 0x10C80,
  FV_RING_PREADJ_X      = 0x10D00,  // $7F0D00 / 0D80: the pre-adjust pair
  FV_RING_PREADJ_Y      = 0x10D80,
  FV_RING_PRIO          = 0x10E00,  // $7F0E00 / 0E80: the priority pair ($0C00 / $0C01)
  FV_RING_PRIO2         = 0x10E80,
  FV_RING_SHAPE         = 0x10F00,  // $7F0F00: the step shape
  FV_TMW_SHADOW               = 0x11522,   // TMW's value $7F:1522, the third data byte of HDMA channel 4's `64 $1520 70 $1520 00` (TM / TS / TMW / TSW on $212C-$212F): 17 while a window wipe or the quad window runs (C0/22DD-22E7, C0/2409), 0 at the wipe op's completion (C0/4070 STA $7F1522, ops FF 92 / 93)
  FV_TSW_SHADOW               = 0x11523,   // TSW's value $7F:1523, the fourth data byte of HDMA channel 4's TM / TS / TMW / TSW record: stored with $7F:1522 (C0/4074 STA $7F1523; 17 from C0/22E7)
  FV_QUAD_COUNTDOWN           = 0x11CE8,   // the quad window's frame countdown $7F:1CE8: op 0xFE stores its duration (C0/3F2E STA $7F1CE8), C0/21E1's entry 6 (C0/2409) counts it down and at 0 clears $0139 and the X channels' deltas
  FV_QUAD_CHAN_VALUE          = 0x11CE9,   // [2 * channel] the quad window's eight channels $7F:1CE9.., the running value in 8.8 (word): op 0xFE seeds each with its start << 8 (C0/3F99 STA $7F1CE9,X); the high bytes are the quad's four vertices (-> $0360 + k, C0/2409)
  FV_QUAD_CHAN_DELTA          = 0x11CF9,   // [2 * channel] the quad window's eight per-frame deltas $7F:1CF9.., signed 8.8 (word): (target - start) << 8 over the duration through the divider (C0/3F7B-3F93 STA $7F1CF9,X); C0/2409 zeroes the X channels' at the countdown's end
  FV_SCRIPT_IMAGE             = 0x12000,   // [k] the location's event script $7F:2000 as C0/56D4 decompresses it; its first byte is the object count (C0/A810 `LDA $7F2000 / ASL`, C0/5BBD and C0/9923's scans start from it), the ops follow from $7F:2001 (an IP counts from there)
  FV_REGROUP_PROGRAM          = 0x13700,   // [byte] the engine's own scripts, copied past the location's (C0/5CEC): $7F:3700, what a follower runs to come back to the lead, 32 bytes (C0/5CEE-5CF8 from C0/5D37): after a battle and for op 0xDA; an IP counts from $7F:2001, so 16FF
  FV_WALK_PROGRAM             = 0x13720,   // [0x20 * member] $7F:3720 / 3740 / 3760, the walk op 0xD9 sends each party member on (C0/5CFC-5D22, the same 32 bytes from C0/5D50 thrice; IP 171F at C0/32EE, 173F at C0/3373)
  FV_WALK_PROGRAM_TILE        = 0x13728,   // [0x20 * member] ...its destination, the operands of the walk's op 0x96: column, row (+1), and the facing op 0xA6 takes after it (+3), from op 0xD9's operands (C0/3311, 331E, 333C; C0/3398, 33A5, 33C3)
  FV_SHOVE_PROGRAM            = 0x13780,   // [byte] $7F:3780, the step aside of an object the lead pushes, `96 column row / FF 9D / 00`, 6 bytes (C0/5D26-5D30 from C0/5D68); IP 177F at C0/324F
  FV_SHOVE_PROGRAM_TILE       = 0x13781,   // ...its destination, a word: column, row (+1) (C0/322A-322E `STA $7F2001,X`, X = 1780)
  FV_BG3_CHARS_STAGE          = 0x15080,   // [byte] the BG3 characters' decompression buffer $7F:5080: the location's BG3 tileset (C0/6DCF-6E21, $1000 bytes) and op 0x29's caption font $FD:0000 (C0/6E27 `LDX #5080 / STX $0303`, $0400 bytes) are decompressed there by JSL C3/0002 and sent to VRAM $5000 by C0/2DC8 ($4B = $5080, $4D = $7F)
};

#endif
