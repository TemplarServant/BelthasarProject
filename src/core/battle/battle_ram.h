// The battle's work-RAM bytes by name: offsets into the $7E plane (CtBattleHost.mem), as the ROM addresses them.
// Each name states what the notes in disasm/notes/battle_*.md derive for the byte; an address without one there
// keeps its number in the code.
#ifndef CT_BATTLE_RAM_H
#define CT_BATTLE_RAM_H

// A scroll record is two words, X then Y. `at` is the first record, k counts them: the layer (BG1, BG2, BG3) in
// BATTLE_SCROLL, SHAKE_OFFSET and FIELD_SCROLL_COUNTERS, the line or the group of lines in the *_SCROLL_REC tables.
#define BR_SCROLL_X(at, k) ((at) + 4 * (k))
#define BR_SCROLL_Y(at, k) ((at) + 4 * (k) + 2)
#define BR_HDMA_TABLE(k) (BR_HDMA_TABLES + 0x2D * (k))

enum {
  BR_PARTY_ALL_DEAD           = 0x0024,   // the main thread's all-PCs-dead latch: 1 when the dead-flag sweep finds no seat alive (C1/B274-B276), STZ at the roster's build (FD/B280), a revive (C1/B291) and C1/B38E; non-zero takes the defeat (C1/8133) and skips the AI's evaluation (C1/8822); the NMI borrows $00-$2A as scratch and puts it back (D1/E7A9, D1/E885)
  BR_MAIN_LOOP_ITERATION      = 0x0027,   // the main loop's iteration counter: C1/8121 INC $0027 at each pass's head; the cursor pass C1/82A2 and the handlers C1/8313 run on its odd values only; inside the NMI $00-$2A is scratch, saved and put back (D1/E7A9, D1/E885)
  BR_WRMPYA_SHADOW            = 0x0077,   // the last value the battle's multiplies wrote to WRMPYA $4202: C1/008B and C1/00AD (and CC/F367) STA $77 beside the register store; the IRQ puts it back in $4202 when $A029 is 0 (D1/FE8A)
  BR_WRMPYB_SHADOW            = 0x0078,   // the last value the battle's multiplies wrote to WRMPYB $4203: C1/0093, C1/00B4 then C1/00C1 (the 16-bit factor's high byte), CC/F36F; the IRQ puts it back in $4203 when $A029 is 0 (D1/FE90)
  BR_WRDIV_SHADOW             = 0x0079,   // the last dividend the divide C1/00D7 wrote to WRDIVL / WRDIVH $4204-$4205 (word; C1/00DC, C1/00E4); the IRQ puts it back (D1/FE71)
  BR_WRDIVB_SHADOW            = 0x007B,   // the last divisor it wrote to WRDIVB $4206 (C1/00EC)
  BR_NMI_FRAME_COUNT          = 0x007C,   // the battle NMI's frame counter (word): LDX $7C / INX / STX $7C a frame unless PAUSED (D1/E7E7); its parity picks the per-line double buffer shown (CD/0AEE) and the side toggle's frames (CD/092F), its low bits pace the effects (CD/097E, CD/1C83, CD/2553); 0 at the boot (D1/F242-F256), 0040 by 80 14 (CD/2B05)
  BR_ENEMY_WALK_SLOT          = 0x009C,   // the enemy slot the walk is on (word, X stored 16-bit): the pose walk's member (C1/3347 STX from GROUP_MEMBERS) and the mover pass's loop 0..7 (C1/371B STX, C1/3732 INC, CMP #08); every mover handler's `LDX $9C` (C1/3742..C1/4048)
  BR_FRAME_WAIT_PENDING       = 0x009E,   // a main-thread frame wait is pending: INC by the waits (C1/007E, CF/FCFB), which spin while it is set (C1/0080 `JSL CD/0036 / LDA $9E / BNE`, CF/FCFD); the frame service clears it at its end (CF/E77B STZ); STZ at the boot (CF/FB7D)
  BR_STRIP_TEXT_POST_REQ      = 0x00A0,   // non-zero: the NMI uploads the posted strip text (slot 0's record $9EEA.., 0x180 bytes to VRAM $7820) and clears it (CF/E334, STZ CF/E37D); 80 from the posts CF/FD02 / FD36 / FD6A; STZ at the boot (CF/FB7D)
  BR_QUEUE_SEAT_ARG           = 0x00A1,   // the seat the ready-queue routines act on: the enqueue C1/1B19 (`LDA $A1 / TAX`, pushes it into PENDING_LIST C1/1B32) and the removal C1/1BAA (C1/1BAC, the dequeue C1/1C10); set by the scanner (C1/8569 from $14, FD/A922), the teardowns (C1/3589 STZ, C1/3591 / C1/3599 INC; C1/B7F3-B805); the frame service saves and restores it (CF/E6D6 PHA, CF/E77D PLA / STA)
  BR_SEAT_BLOCK_OFS           = 0x00A2,   // the seat's block offset (word) while the strip's HP digits are built: CC:F8ED[2 * seat] (C1/034E)
  BR_SCHED_GROUP              = 0x00A4,   // the group counter 0..3: the NMI's upload steps it, wrapping at 4 (CF/E477); the walk dispatch reads it (C1/2DA2)
  BR_MUL8X16_FACTOR8          = 0x00A5,   // the 8 x 16 multiply C1/00A7's 8-bit factor (C1/00AB LDA $A5 -> $4202): the pose (C1/1C7D), a facing (C1/3399, C1/35F3, C1/4293)
  BR_MUL8X16_FACTOR16         = 0x00A7,   // the 8 x 16 multiply C1/00A7's 16-bit factor, low byte then high (C1/00B2 LDA $A7, C1/00BA LDA $A8 -> $4203): the cell-assembly stride CC:F40A[2 * type] (C1/1C6E-1C78), the pose stride POSE_STRIDE_LO / _HI (C1/339B-33A3, C1/35F8)
  BR_MUL8X16_PRODUCT          = 0x00A9,   // the 8 x 16 multiply C1/00A7's product, 24 bits little-endian $A9..$AB (C1/00BC STZ $AB, C1/00C6 STX $A9, C1/00CA-00CF $AA += the high partial); the callers add its low word (C1/1C8E ADC $A9, C1/33CA)
  BR_MUL8X8_FACTORS           = 0x00AD,   // [0..1] the 8 x 8 multiply C1/0089's two factors (C1/0089 LDA $AD -> $4202, C1/0091 LDA $AE -> $4203); the gather's mirrored cell copy borrows the pair as its destination pointer (C1/1DD3)
  BR_MUL8X8_PRODUCT           = 0x00AF,   // the 8 x 8 multiply C1/0089's product (word; C1/009D LDA $4216 / C1/00A1 STA $AF); the gather then keeps 7E in it for its PHB / PLB pair (C1/1CE2-1CE4)
  BR_DIV16X8_DIVIDEND         = 0x00B1,   // the 16 / 8 divide C1/00D7's dividend (word, C1/00DA, C1/00E2)
  BR_DIV16X8_DIVISOR          = 0x00B3,   // ...its divisor (C1/00EA)
  BR_DIV16X8_QUOTIENT         = 0x00B5,   // ...the quotient (word, C1/00FE)
  BR_DIV16X8_REMAINDER        = 0x00B7,   // ...and the remainder (word, C1/0104)
  BR_GATHER_REC_PTR           = 0x00BA,   // the cell gather C1/1C4A's read pointer into the pose's cell-assembly record (long, the bank at +2): ASSEMBLY_PTR + pose x stride (C1/1C89-1C90, bank C1/1C9B-1C9E); the cell words are read `LDA [$BA]` and it steps 2 a cell (C1/1CF8, C1/1F23), then the dx / dy bytes `LDA [$BA],Y` (C1/1F5F)
  BR_GATHER_SHEET_PTR         = 0x00BD,   // the cell gather C1/1C4A's sheet base (word): SHEET_PTR[3 * combatant]'s address (C1/1C92-1C95 `LDA $1C57,X / STA $BD`, 16-bit; the bank goes to DB, C1/1CA0 PHA); a cell's source = (cell & 07FF) * 32 + it (C1/1D4A-1D50 ADC $BD)
  BR_IDLE_WINDOW_POSE_PTR     = 0x00C0,   // the walk commit's long pointer to the enemy's pose windows: POSE_WINDOW_PTR[3 * combatant]'s three bytes (C1/3385-3392 from $1CA2,X); `LDA [$C0],Y` reads the eight poses into ENEMY_IDLE_POSE (C1/33DF)
  BR_IDLE_WINDOW_DWELL_PTR    = 0x00C3,   // the walk commit's long pointer to the enemy's pose dwells: POSE_DWELL_PTR[3 * combatant]'s three bytes (C1/3376-3383 from $1CC3,X); `LDA [$C3],Y` reads the eight dwell codes, through CC:FBCE, into ENEMY_IDLE_DWELL (C1/33F4)
  BR_GROUP_UPLOAD_REQ         = 0x00E5,   // non-zero: this frame's NMI uploads one group and steps SCHED_GROUP (CF/E3F8 LDA $E5 / BNE; C1/369A INC, C1/367D STZ)
  BR_BAND_SIDE_REQ            = 0x00EC,   // the HUD strip's side wanted, 0 top / 1 bottom: ($2989 & 02) >> 1 at the boot (CF/FB65), C1/1A60 out of the hand's way; $CA21 follows it (CD/093A)
  BR_MENU_PAD                 = 0x00EE,   // the menu pass's pad word, ORed from $CC97 (CD/0384), cleared by C1/179C: A 80, X 40, L 20, R 10, B 08|02, Y 01; +1 the directions
  BR_JOYPAD_HELD_WORD         = 0x00F8,   // the decoded held-pad word the NMI's `JSL C2/8002` (C2/84D2) leaves (CD/09C6, CD/091A): CD/0348 copies it into PAD_HELD, CD/0953 takes bit 0 (Y) for the HUD's side toggle, CD/01F2 bit 7 (A) cuts the results' dwell
  BR_FIELD_IDLE_COUNTER       = 0x0158,   // the field's idle counter (word), counted by the field's frame wait C0/EC60: ($0158 + 1) & 83FF (C0/EC62-EC69); the fight's entry passes through that wait once (C0/18A4), the idle chain C0/A1E9 compares it with 02FF
  BR_FIELD_PARTY_OBJ          = 0x0197,   // [2 * seat] the field's party object slots $0197 / $0199 / $019B: the object's index x 2, bit 7 none (C0/394E scans them, C0/0871); the battle's draw maps each PC to its field object by them
  BR_FIELD_ENEMY_SLOT_OBJ     = 0x01A3,   // [slot] the staging's slot -> object back-map $01A3..$01AA: the field object (index x 2) staged into enemy slot k, FF-filled first (C0/0557 `$01A3 + slot = objIdx * 2`); the return reads it (battle_forest_return.md)
  BR_MSG_ARGS                 = 0x0200,   // [0..] the message's arguments, read by the text builder's argument cursor: the results lines' numbers (FD/AD26..), a name's id (C1/B379, C1/1A1C)
  BR_MSG_ID                   = 0x020C,   // the message's index in the pointer table at MSG_TABLE_PTR (CD/025E)
  BR_MSG_TABLE_PTR            = 0x020D,   // the long pointer to the strings' pointer table: CE:EF11 (CD/01B6), CC:CBC9 (CD/0298), CC:3A09 (CD/0322)
  BR_MSG_DEST_PTR             = 0x0210,   // the long pointer to the buffer the text engine composes the message's glyphs into: 7E:B400 (CD/0267 LDX #B400 / STX $0210, LDA #7E / STA $0212)
  BR_MSG_CHAR_QUOTA           = 0x0213,   // the characters the text engine C2/0009 renders this call: 01 a frame from the frame service (CD/04DF `LDA #01 / STA $0213 / JSL C2/0009`), the caller's A at CD/027F (40: the whole string)
  BR_MSG_ENGINE_ANSWER        = 0x0215,   // the text engine C2/0009's answer: 10 while the string is not finished, 0 on the call that reads the terminator; CD/04ED copies it to MSG_DRAW_STATE
  BR_MSG_PAUSE_LENGTH         = 0x0216,   // the byte after the text's pause code (03 n), left by the text engine with its answer 3 (C2/5945-5947 `LDA [$31] / STA $16`, D = $0200): the field's textbox waits n * 15 frames, and at 0 keeps the wait it has (C0/21A8-21BE)
  BR_LZ_OUTPUT_LENGTH         = 0x0306,   // the decompressor C3/0002's output length (word): C3/08A6 stores the end offset - the start ($0303) there (D = $0300); C1/4884 puts two zero bytes after the frame packet at $2D00 + it
  BR_PLAY_CLOCK_SECONDS       = 0x0401,   // the play clock's seconds 0..59: the second of C2/85AE's six counters at $0400 (limits C2:85D0 = 3C 3C 0A 06 0A 0A); the Wondershot's routine takes it mod 10 for its scale (C1/EE2B `LDA $0401`, C1/C92A)
  BR_OBJSLOT_REC              = 0x0520,   // [12 * k] the twelve palette-effect (objslot) records $0520-$05AF; byte 0: mode << 4 | count, 0 off (FD/E3BD, D1/F43C)
  BR_OAM_MIRROR               = 0x0700,   // [4 * entry] the OAM mirror $0700-$08FF (X, Y, name, attribute) and its high table after it: the NMI's DMA ships $0220 bytes from here (CF/E300-E330); the park CE/F066 and the compose CF/E83A write entries 4 on, the main loop entries 0-3
  BR_FX_CLOUD_OAM_X           = 0x0710,   // [4 * k] the effect program's sprite cloud, sixteen 4-byte OAM records staged at $0710 (OAM entry 4 on), byte 0 the X: the slot's point + the template $4500 + 4k (op 80 09, CD/2C16-2C6F); +1 FX_CLOUD_OAM_Y, +2 the tile $4502 + 4k, +3 the attribute $4503 + 4k | 30
  BR_FX_CLOUD_OAM_Y           = 0x0711,   // [4 * k] the Y of the effect program's sprite cloud, sixteen 4-byte OAM records staged at $0710 (OAM entry 4 on): the slot's point + the template $4501 + 4k, F0 when off the screen (op 80 09, CD/2C16-2C57)
  BR_OAM_HIGH_TABLE           = 0x0900,   // [entry / 4] the OAM mirror's high table $0900-$091F, 2 bits an entry (X bit 8, size): the compose ORs CF/EB60-EB7C's masks in; byte 0 = entries 0-3 (AA four large sprites, |= 55 hidden C1/1AFE, FF at the victory's teardown CF/FCC7-FCC9)
  BR_FX_CLOUD_OAM_HIGH        = 0x0901,   // the OAM high table's bytes of the sprite cloud FX_CLOUD_OAM_X: entries 4 on, four entries a byte
  BR_FX_LINE_WAVE             = 0x0A00,   // [4 * record] the effect's per-line wave table $0A00-$0AFF: 64 four-byte records whose first word, sign-extended, the scroll refill adds to the H scroll of the FX_LINE_WAVE_LAYER layers (CD/083B-0885, CD/07C0); op 8F builds 32 or 64 (CD/253B), op E7 fills the halves $0A00 / $0A80 with +- FX_SPLIT_SHIFT (CD/18A5-18BC); 80 0C a byte wave over the same $0A00..$0AFF (CD/2B69)
  BR_STRIP_FRAME              = 0x0B40,   // [i] the HUD strip's frame tilemap, 0x180 bytes, uploaded to VRAM $7A00 on STRIP_UPLOAD_REQ (CF/E37F): the default D1:5800 (C1/1C3A), the item list's D1:5BD0 (C1/1306-1313)
  BR_STRIP_TEXT               = 0x0CC0,   // [2 * cell] the HUD strip's text image, the command level: rows 1..6 of the BG3 text map, 0x40 bytes a row, a tile then its attribute a cell (2900 blank); C1/0299 rebuilds its 0xC0 cells, CF/FD13 posts its 0x180 bytes to VRAM $7820; the boot clears $4C0 bytes from it, through the item list's $0E80 (CC/E4DC)
  BR_ITEM_LIST_TEXT           = 0x0E80,   // [2 * cell] the item list's text image, 0x180 bytes, laid out as BR_STRIP_TEXT: cleared (C1/0963-0971), three rows of it built by C1/09B0, posted by CF/FD6A
  BR_ITEM_ARROW_UP_CELL       = 0x0EFC,   // the item list's up arrow, the cell at row 2 col 30 of the list text $0E80: tile 7F, FF blank when ITEM_SCROLL = 0; +1 its attribute 29 (C1/18C2-18EC)
  BR_ITEM_ARROW_DOWN_CELL     = 0x0FFC,   // the item list's down arrow, the cell at row 6 col 30 of $0E80: tile 7F, FF blank when ITEM_SCROLL = FA; +1 its attribute A9 = V-flipped (C1/18DD-1900)
  BR_ITEM_STAGE               = 0x1580,   // [5 * rec] the battle's item list, 256 records: +0 the id, +2 bit 7 not usable, +3 the count (C1/CDFF build, C1/14AC, C1/1688 DEC)
  BR_TECH_RECORDS             = 0x1A80,   // [0x8C * seat + 7 * slot] the seats' tech records, 7 bytes each, FF where there is none (0x1A4 bytes of FF, FD/AD09); C1/0DB0 copies the one under the cursor to TECH_CURSOR_REC
  BR_PC_WEAPON                = 0x1C48,   // [5 * seat] the seat's equipped weapon id, the sheet's +$29 (FD/AF13 LDA $0029,X, FD/AF2E STA); C1/4341 takes the actor's into $A4E7, C1/0FE3 tests Frog's against 42
  BR_SHEET_PTR                = 0x1C57,   // [3 * combatant] the combatant's sheet source, a long pointer (E4:2000[3 * id] for a PC; CC/E97A-EA30, CC/EAC4-EB62); the gather C1/1C4A reads it
  BR_ASSEMBLY_PTR             = 0x1C78,   // [3 * combatant] the combatant's cell-assembly records' base, a long pointer (E4:2300[3 * id] for a PC; CC/E97A-EA30); the gather adds pose x stride (C1/1C89)
  BR_POSE_WINDOW_PTR          = 0x1C99,   // [3 * combatant] the combatant's pose windows' base, a long pointer: E4:2600[2 * id] with bank E4 (CC/E97A-EA30 the seats, CC/EB0E the enemies' $1CA2,Y); C1/4D29 hands the word to $A1E8, the PC pose tick C1/2E00 reads it
  BR_POSE_DWELL_PTR           = 0x1CBA,   // [3 * combatant] the combatant's pose dwells' base, a long pointer: E4:2800[2 * id] with bank E4 (CC/E97A-EA30 the seats, CC/EB17 the enemies' $1CC3,Y); C1/4D35 hands the word to $A1FE
  BR_TECH_ROW_SELECTABLE      = 0x1CDB,   // [row 0..19] the open Tech list's rows the cursor may stop on: 0 for a header / empty entry (TECH_LIST >= FB), else 1 (C1/0AD3 builds; C1/13AD up and C1/13F4 down skip the zeros)
  BR_FOOT_X                   = 0x1D0C,   // [combatant] the live foot X (CC/EA82 boot, CF/EC9D the mover)
  BR_FOOT_Y                   = 0x1D23,   // [combatant] the live foot Y (CC/EA82 boot, CF/ECA8 the mover)
  BR_CELL_BYTE_COUNT          = 0x1D7F,   // [combatant] the cells' OAM byte count the compose walks ($1D73,X, X = combatant + 0C): 0F a PC (CC/E960), CC:F505[the layout] an enemy (CC/EA7E); CF/E8CB skips the cells at 0, CF/E8E8-E8EF makes ($73 + 1) >> 4 template groups of it
  BR_FIELD_SCROLL_COUNTERS    = 0x1D87,   // [2 * k] the field's six scroll counters (words; BG1 X, Y, BG2 X, Y, BG3 X, Y) as the fight takes them over: C0/06CE-0712 copies each to $2C5A.. and $2C70.., CD/0CC6 fills the arena lines' scroll records from $2C70..
  BR_SOUND_CMD                = 0x1E00,   // the sound driver's mailbox, the command byte for JSL C7/0004 (-> $2140, C7/062D); +1 / +2 / +3 its three parameters (-> $2141 / $2142 / $2143, C7/061E-062A). What they hold is the command's: a song (10, 11, 14, 15) +1 its id, and the loader fills +2 / +3 from the song's record (C7/0A45-0A51, +3 the echo delay); a sound effect (18, 19) +1 its id, +2 the pan (C0/1B90-1B9F, C1/619F-61B5); 70 +1 non-zero for the battle's mode (C7/08E5); 71 +1 the instrument (C7/075B); 81-83 a fade, +1 its length in sevens of ticks, +2 the volume; F2 stops the effects, +1's bit 0 picking set B; F6 the fast mode, no parameter (disasm/notes/audio_spc_driver.md, the command table); FC the echo delay in +1's low nibble (C7/0647). Posted by the field (C0/1B90), the fight (C1/619F), the menus (C2/CF39 an effect, C2/CBF7 a fade) and the stages (C3/09C0 a song, C3/0AE7 an effect)
  BR_CGRAM_BASE               = 0x2000,   // [2 * colour] the base CGRAM page (word), the colours the live page $2200 goes back to (FD/E82C writes it, C1/4A25 MVN copies it over CGRAM_LIVE)
  BR_CGRAM_LIVE               = 0x2200,   // [2 * colour] the live CGRAM page (word); the base page is $2000 (FD/E82C writes it, C1/4A25 MVN)
  BR_INVENTORY_ID             = 0x2400,   // [i] the inventory's item ids, 0 free (C1/B50E, FD/B01C)
  BR_INVENTORY_COUNT          = 0x2500,   // [i] the inventory's counts, parallel to INVENTORY_ID (C1/B52E)
  BR_CHAR_SHEET               = 0x2600,   // [0x50 * char id] the characters' sheets, 0x50 bytes each: +3 HP, +5 max HP, +7 MP, +9 max MP (words), +0B..+11 the stats, +29 the weapon; a seat's battle block is its first 0x50 bytes (FD/AE52), the demo's are CC:0000 x 0230 (FD/B347)
  BR_TECH_LEARN_COUNT         = 0x2830,   // [char id] the single techs learned (C1/F46F reads, C1/F517 INC)
  BR_TECH_LEARNED_BITS        = 0x2837,   // [char id] the character's learned single techs, a bit per tech, MSB first (C1/C96A-CA19 builds the lists from it; the victory's learn pass sets them)
  BR_COMBO_LEARNED_BITS       = 0x283E,   // [CC/2778 row] the combo techs' learned bits, a byte per row of CC/2778: rows 0-14 the pairs, bits 7 / 6 / 5 their three duals (ids 39 + 3 * row.., C1/CA1A, CB19); rows 15-29 the triples 66-74, bit 7 (C1/CCCB); the victory ORs them in (C1/F295, C1/F5C4)
  BR_REWARDS_OFF              = 0x2880,   // non-zero: the victory gives no items, gold, XP, TP or techs (C1/83D9 `LDA $2880 / CMP #00 / BNE ->83F5`)
  BR_PARTY_CHAR_ID            = 0x2980,   // [seat] the party's character id; bit 7 = empty seat
  BR_BATTLE_FLAGS             = 0x2989,   // the battle's flags (bit 1 band layout, bit 5 demo, bit 7 no running away)
  BR_CONFIG_ATB               = 0x2990,   // Config: bit 6 ATB Active/Wait, & 7 the battle speed
  BR_CONFIG_CURSOR_MEMORY     = 0x2991,   // Config: bit 6 command cursor memory, bit 7 list cursor memory
  BR_CONFIG_BATTLE_GAUGE      = 0x2992,   // Config: the Battle Gauge option 0 Off / 1 / 2 ($0D8A & 3, saved with $2990 / $2991); CC/E391-E399 maps it through CC:FBC5 into HUD_LAYOUT
  BR_DEMO_BATTLE_INDEX        = 0x29AC,   // which demo battle this is, the index of the demo's tables: FD:B99C[2 * it] the sheets' HP / MP (FD/B2EC), FD:B957[2 * it] the scripted command records (C1/B743); read only, no writer known
  BR_RNG_CURSOR_KEPT          = 0x29AD,   // the battle RNG cursor kept between fights: C1/800A seeds $26 and CRIT_RNG_INDEX from it, C1/8443 hands the final $26 back
  BR_RECRUITED_CHARS_MASK     = 0x29AF,   // the recruited characters, bit 7 = character 0: C1/F9F8 walks it for the reserve members' share of the XP (those with CHAR_SEAT bit 7); the menus AND equip masks with it (C2/AEB6)
  BR_PC_STAGE_REC             = 0x29B0,   // [5 * seat] the seats' staging records from the field, 5 bytes: +0 / +1 the foot's tile X / Y, +2 / +3 the fine X / Y (foot = 16 * tile + fine), +4 the pose; CC/E933 copies the fifteen bytes to $96A4 (-> $1D0C / $1D23 CC/E944, BOOT_POSE CC/E965); ENEMY_STAGE_REC follows at $29BF
  BR_ENEMY_STAGE_REC          = 0x29BF,   // [12 * slot] the enemies' staging records
  BR_ENEMY_STAGE_CLASS        = 0x29C6,   // [12 * slot] an enemy's staging record +7 (C0/05B2-05D4): bits 0-1 the field object's class ($1201), 6 its move mode was 6 (it survives the fight's end), 7 the object was shown ($1A81); the teardown keeps bit 6 only (C1/B3BB)
  BR_BATTLE_FLAGS_2           = 0x2A1F,   // the battle op D8's second operand (C0/3A9E): bit 5 a defeat is allowed, the script goes on (C0/0298), bit 6 the field's music plays through the fight (C0/1BB7, CD/03CC; CD/03B9 clears it with $2A21 bit 7)
  BR_BATTLE_FLAGS_3           = 0x2A21,   // the fight's third flag byte, only read by the battle: bit 0 the 64-wide arena (FX_PPU_MASK = FD D1/F337, BG2SC bit 0 off CD/0CB3, the 31-packet load CD/0EFD, CD/0E52's + 20), bit 1 keeps the OBJ objslot records (D1/F2DD), bit 4 the plain boss death (CD/005B), bits 0 | 4 the end jingle (CD/03EE), bit 7 gives up BATTLE_FLAGS_2 bit 6 (CD/03B4); STZ CD/0438. Its writer is NOT derived (audio_song_selection.md sec. J.2)
  BR_FIELD_WINDOW_PROP_PLANE  = 0x2A23,   // [(y & 0xF0) | (x >> 4)] the 16x16 camera window of the field's property plane $7E:7000, a byte per tile (the field transfer C0/03A4-0407): its bit 7 is ARENA_GRID's bit 7 (CC/E4AA)
  BR_FIELD_WINDOW_SOLID_PLANE = 0x2B23,   // [(y & 0xF0) | (x >> 4)] the 16x16 camera window of the field's mover-solid plane $7E:7040 (C0/03A4-0407): its bit 7 >> 1 is ARENA_GRID's solid bit 6 (CC/E4A2-E4A8)
  BR_CHAR_NAME                = 0x2C23,   // [6 * char id] the characters' names, 6-byte records: up to five glyph codes and 00; CC/E61B copies a seat's five into $9403 + 5 * seat by CC:F846
  BR_GOLD                     = 0x2C53,   // the party's gold, 24 bits little-endian: the victory adds the fight's total (C1/D0A2)
  BR_FIELD_BGSC               = 0x2C56,   // [0..3] the field's BG1SC BG2SC BG3SC handed to the fight, +3 = 00 (C0/066D-068D: $1D7D | $1D84, $1D7F | $1D85, $1D81 | $1D86): the stager copies them to HDMA channel 0's record $BC85..$BC88 (CD/0CA1-0CB0, CD/0CF6)
  BR_FIELD_SCROLL_ENTRY_COPY  = 0x2C5A,   // [2 * k] the field's six scroll words as the entry copies them a second time, beside BATTLE_SCROLL: C0/06D3..070A `STA $7E2C5A..$7E2C64` (C0/06CE-0712); written only -- no reader in the battle banks
  BR_FIELD_TM                 = 0x2C66,   // the field's TM handed to the fight, +1 its TS (C0/0691 from $0BD7 / $0BD8): CD/0CFC stages them into PPU_STAGE_TM; bit 2 of either (BG3 on) makes the effect load's 15-packet path (CD/0F16) and the teardown's CD/0E61
  BR_FIELD_CGWSEL             = 0x2C6A,   // the CGWSEL the field hands to the fight, 02 (C0/06A9), then +1 CGADSUB = $0BDF, +2 COLDATA = $21, +3 SETINI = 00 (C0/06AF-06BE): CD/0D08 and CD/0D14 stage the four into PPU_STAGE_CGWSEL
  BR_FIELD_BGMODE             = 0x2C6E,   // the BGMODE the field hands to the fight, 09 (C0/06C2), then +1 the MOSAIC, 00 (C0/06C8): CD/0D0E `LDX $2C6E / STX $BE99` stages the pair into BGMODE / MOSAIC
  BR_FIELD_MOSAIC             = 0x2C6F,   // the MOSAIC value the field hands to the fight (C0/06C8 stores 00): CD/0D0E's `LDX $2C6E / STX $BE99` stages it into MOSAIC with $2C6E into BGMODE
  BR_BATTLE_SCROLL            = 0x2C70,   // [2 * k] the fight's six scroll words, BG1's pair, BG2's, BG3's: C0/06CE-070E copies the field's $1D87..$1D91 (also to $2C5A); CD/0CC2 fills the arena lines' $BC89 / $BD09 / $BD89 records from them; the field's layer drift C0/2C41 keeps BG2's and BG3's moving (STA $7E2C74..)
  BR_CHAR_CMD_CURSOR_MEMORY   = 0x2C7C,   // [4 * char id] the character's remembered command row, kept between fights (byte 0 of the 4-byte record whose +3 is CHAR_TECH_MEMORY_ID): CF/FC84 saves CMD_CURSOR_SAVED,seat when CMD_CURSOR_MEMORY; the boot gives it back (CE/E8D2..)
  BR_CHAR_TECH_SCROLL_MEMORY  = 0x2C7D,   // [4 * char id] the character's remembered Tech list scroll, kept between fights: CF/FC8F saves TECH_SCROLL_MEMORY,seat when LIST_CURSOR_MEMORY; the boot gives it back unless TECH_LIST no longer holds the tech there (CE/E90E)
  BR_CHAR_TECH_CURSOR_MEMORY  = 0x2C7E,   // [4 * char id] the character's remembered Tech list cursor row, kept between fights: CF/FC95 saves TECH_CURSOR_MEMORY,seat when LIST_CURSOR_MEMORY; the boot gives it back unless TECH_LIST no longer holds the tech there (CE/E90E)
  BR_CHAR_TECH_MEMORY_ID      = 0x2C7F,   // [4 * char id] the tech the character's remembered Tech cursor was on ($A0D8,seat = TECH_CURSOR_REC's id at the confirm C1/1650), kept between fights with $2C7C-7E (CF/FC9B saves); the boot drops the cursor / scroll memory when TECH_LIST no longer holds it there (CE/E90E)
  BR_ITEM_SCROLL_KEPT         = 0x2C98,   // the item list's scroll kept between fights: CF/FCA9 saves ITEM_SCROLL when LIST_CURSOR_MEMORY, the boot gives it back (CE/E922)
  BR_ITEM_CURSOR_KEPT         = 0x2C99,   // the item list's cursor row kept between fights: CF/FCAF saves ITEM_CURSOR when LIST_CURSOR_MEMORY, the boot gives it back (CE/E922-E930)
  BR_FX_SHEET_BUFFER          = 0x2D00,   // an effect's tiles on their way to video memory, $400 bytes a sheet (CD/3ED2, CD/0FDA), and the packet its frames' tables are unpacked to (C1/486A); the boot builds the fight's common sprite tiles here (FR_BATTLE_OBJ_SHEET_MIRROR)
  BR_POPUP_GLYPH_TILES        = 0x2F00,   // [32 * tile] the digits' sixteen tiles in the common sprite sheet the boot builds at $2D00 (CC/EE8C-EECB)
  BR_FX_FRAME_TABLE           = 0x4500,   // [CC:F7C0[2 * frame] + 4 * cell] the effect's frame table, 4-byte cells (X, Y, tile, attributes) built by C1/4949 from the frame stream: +0 the cell's X, CC:F820[column] (C1/4949); frame f sits at f * C0; op 80 09 adds a slot's point to its first sixteen cells (CD/2C16), the object draw reads it (CF/EF21)
  BR_FX_ONECELL_TABLE         = 0x5D00,   // [8 * i] the sixteen one-cell effect frames, 8 bytes apart (X, Y, tile, attributes), filled by C1/48B3: +0 the X, 0; an object whose record's byte 3 has bit 7 draws from here instead of FX_FRAME_TABLE
  BR_ASC_STORE                = 0x5D80,   // [i] the animation script's store file $5D80-$5DBF.., wiped per action by CC/F06B: ops 34 / 37 INC / DEC (C1/5931, C1/5956), op 41 copies (C1/59E4)
  BR_FX_PROGRAM_RUNNING       = 0x5D9B,   // the action's effect programs run (= ASC_STORE + 1B): CD/0E11 INC, CD/1648 STZ when both slots idle; CD/0DFA and C1/40D3 wait on it
  BR_ASC_SYNC_22              = 0x5D9C,   // the cross-track sync counter op 22 waits on (C1/5743): op 35 INC (C1/5940), op 38 DEC (C1/5965)
  BR_ASC_SYNC_24              = 0x5D9D,   // the cross-track sync counter op 24 waits on (C1/5756): op 36 INC (C1/594B), op 39 DEC (C1/5970), op 32 sets (C1/590C)
  BR_ASC_STORED_POINT         = 0x5D9E,   // the script's stored point, X then Y (op 33 / op 44 C1/5A3E store, C1/541B and C1/6F40 read); a line step leaves 0 at its end (C1/746F), which op 21 polls on +1
  BR_ASC_BOUND_POINT          = 0x5DA0,   // [2 * k] the script's bound points, X then Y: ops 3D-40 / 45-46 store a resolved position; the effect programs read them (CD/18DF, CD/24FE)
  BR_PC_LADDER_ENTRANCE       = 0x5DDD,   // the PC pose ladder was armed by the entrance: 1 from C1/3504, STZ by the defeat's C1/3563 (0 at the victory); C1/36EF reads it on a zero dwell, both arms reaching C1/3705
  BR_PC_LADDER_DEFEAT         = 0x5DDE,   // 1 = the pose ladder's defeat arm (C1/3566; STZ at the entrance C1/3509): C1/36AC then skips the dead check, so a fallen PC plays the defeat window
  BR_PC_LADDER_WINDOW         = 0x5DF1,   // [2 * seat] the PC pose ladder's window offset (word): 0000 / 0030 the entrance (C1/34EB / C1/34F7), 0028 the victory (C1/35CA), 0020 the defeat (C1/355A); C1/3617 / C1/3621 add it to the seat's dwell and pose pointers ($1CBA / $1C99)
  BR_MOVE_REQ_BY_COMBATANT    = 0x5E0A,   // [combatant] ENEMY_MOVE_REQ indexed by combatant (= $5E0D - 3): 04 with STOP, a character's too (C1/B216-B21F); C1/DE07 `STA $5E0A,X` zeroes a dying enemy's request (X = the victim, CPX #03 first), the turn gate C1/84A3 reads it
  BR_ENEMY_MOVE_REQ           = 0x5E0D,   // [slot] the move mode the AI requested ($AEE5, C1/982D); goes live into $974A at C1/336A
  BR_TARGET_REQ_BY_COMBATANT  = 0x5E12,   // [combatant] ENEMY_TARGET_REQ indexed by combatant (= $5E15 - 3, enemies only): the dead-flag sweep C1/B248 `LDA $5E12,Y` (CPY #03 first) takes a gone enemy's target, and drops its remembered $B23F / $B2B3 when that target is gone too
  BR_ENEMY_TARGET_REQ         = 0x5E15,   // [slot] the target the AI's evaluation stored (TARGET_LIST[0], C1/9836); C1/3742 refreshes the mover's $9752 from it
  BR_ENEMY_MOVE_REQ_SAVED     = 0x5E1D,   // [slot] ENEMY_MOVE_REQ saved at class 4's settle (C1/3B40-3B48 `$5E1D,X := $5E0D,X`) and given back at C1/3790
  BR_COMBATANT_BLOCK          = 0x5E2D,   // [0x80 * combatant] a combatant's 0x80-byte battle block (FD:A80B; a PC's is its sheet's first 0x50 bytes, FD/AE52; the enemies' from $5FAD): +0 the id, +2 bit 0 low HP, +3 CUR_HP, +5 max HP, +1D bit 7 dead (C1/B2B1), +1E.. the status bytes
  BR_COMBATANT_FLAGS          = 0x5E2F,   // [0x80 * combatant] the battle block's +2: bit 0 the HP is down to an eighth of the most (C1/B093-B0AF; the status scan takes the weak pose from it, C1/302E)
  BR_CUR_HP                   = 0x5E30,   // [0x80 * combatant] the current HP (word), the battle block $5E2D's +3 (C1/ED12 applies the damage)
  BR_MAX_HP                   = 0x5E32,   // [0x80 * combatant] the most HP (word), the battle block's +5 (C1/0366, C1/03E1, C1/B09D)
  BR_CUR_MP                   = 0x5E34,   // [0x80 * combatant] the current MP (word), the battle block's +7 (C1/041F, C1/066B; C1/ED27-ED65 spend and give it)
  BR_COMBATANT_LEVEL          = 0x5E3F,   // [0x80 * combatant] the level, the battle block's +12: the hit roll's level term compares the two (C1/DFD6-DFDC), the PCs' and the magic formulas multiply by it (C1/E207, C1/FACD)
  BR_COMBATANT_ATTACK_REC     = 0x5E48,   // [0x80 * combatant] the battle block's +1B, the record of the combatant's own plain attack: what an enemy's attack op with first operand 1 runs (C1/9A02-9A14 into ACTION_REC_INDEX)
  BR_COMBATANT_STATUS         = 0x5E4A,   // [0x80 * combatant] the battle block's +1D, the status bytes: the first's bit 7 the combatant is down (C1/B283-B2B4); the scan C1/2FE3 reads the ones after it by CC's table
  BR_COMBATANT_STAMINA        = 0x5E64,   // [0x80 * combatant] the stamina, the battle block's +37: poison takes the most HP / (half of it + 8) and waits its reload + this (C1/88FA-890C); the attack term of C1/E370
  BR_COMBATANT_CRIT_RATE      = 0x5E72,   // [0x80 * combatant] the critical's rate in percent, the battle block's +45 (C1/ED8C, against a 0..99 roll; the boot's FD/B3F8)
  BR_ENEMY_BLOCK              = 0x5FAD,   // [0x80 * slot] an enemy slot's battle block (= COMBATANT_BLOCK + 3 * 0x80, FD:A811): +0 the enemy id (FD/B43C-B45D), +3 its HP
  BR_ARENA_GRID               = 0x7BFD,   // [(y & 0xF0) | (x >> 4)] the arena's 16x16 collision grid, a byte per 16 px tile: C0 the border, bit 6 solid ($2B23 bit 7 >> 1), bit 7 from $2A23 (CC/E45E-E4B8); the walk probe C1/6B78 stops on C0; CC/F110 copies it to $7CFD
  BR_MSG_WINDOW_ROWS          = 0x7FFD,   // [2 * cell] the message window's tilemap rows, 0x300 bytes, made once at the boot (CC/E4FC-E563): twelve rows, for the map at VRAM $7800
  BR_STRIP_TEXT_ROW0          = 0x81BD,   // [2 * cell] the HUD strip's text row 0, 0x40 bytes the boot sends to VRAM $7800 once (CC/E0AF); rows 1 on are STRIP_TEXT
  BR_POPUP_OAM                = 0x922D,   // [16 * combatant + 4 * digit] the damage numbers' staged OAM entries, four 4-byte entries (X, Y, tile, attributes) a combatant, $922D-$92DC: ShowDamage fills them (C1/5C9A `STA $922D,X`, C1/5C9F $922E, C1/5CA4 $9230), F0 at its first visit (C1/5AE0); the compose copies a row to the mirror $0700 (CF/EEC3-EED8)
  BR_POPUP_OAM_HIGH           = 0x92DD,   // [combatant] the damage number's OAM high-table byte for its row of four entries: ShowDamage stores $84 & 3F (C1/5CB5 `STA $92DD,Y`), 0 at its first visit (C1/5AF1); the compose copies it to the high table $0900,Y (CF/EEB0-EEB3)
  BR_CMD_RECORD               = 0x93EE,   // [7 * seat] a seat's command record; byte 0: 80 pending, 40 confirmed (C1/8562, C1/16EB)
  BR_SEAT_NAME                = 0x9403,   // [5 * seat + i] the seats' names, five glyph codes each: CC/E61B copies CHAR_NAME's five by CC:F846[char id]; CC/E659 reads a seat's by CC:F83F[seat] into the name buffer $94A0
  BR_SEAT_NAME_ROWS           = 0x9412,   // [CC:F837[seat] + i] the seats' names laid on two rows by C1/01A9, ten bytes a seat: the five characters ($94A0) then the five codes of the row above ($94B0) (CC/E686-E6B3)
  BR_DIGIT_VALUE              = 0x9499,   // the number to draw (word), the converter's input (C1/0123, C1/0178; put in by C1/0361, C1/03E4, C1/0422)
  BR_DIGIT_THOUSANDS          = 0x949C,   // the number converter's thousands tile: FF from the converters of two and three digits (C1/016F, C1/01A4), CF/FE1B's for four
  BR_DIGIT_HUNDREDS           = 0x949D,   // the number converter's hundreds tile (C1/016A), FF from the one of two digits (C1/01A1); C1/104E blanks a leading 0
  BR_DIGIT_TENS               = 0x949E,   // the number converter's tens tile (CC:F903[digit]; C1/0174 two digits of $9499, the three-digit one too); C1/104E blanks a leading 0 (tile 73) to FF
  BR_DIGIT_ONES               = 0x949F,   // the number converter's ones tile (CC:F903[digit], C1/018D-01A4)
  BR_NAME_BUFFER              = 0x94A0,   // [x] the name work buffer, 00-ended codes: a seat's five (CC/E659), a tech's eleven CC:15C4 (C1/0B57), an item's eleven CC:0B5E (C1/09BF), a header's eighteen CC:FB4B (C1/0B3A); C1/01A9 copies it to NAME_ROWS_SOURCE and lays the characters' row back here, FF-filled, with the row above in NAME_ROW_ABOVE
  BR_NAME_ROW_ABOVE           = 0x94B0,   // [x] C1/01A9's upper row for the name in NAME_BUFFER, a code a character: FF none, 71 over a code 40-68, 72 over 69-72 (C1/01C5-01F6); copied into SEAT_NAME_ROWS + 5 (CC/E686-E6B3), the Tech list's and the item list's upper rows (C1/0B9B-0BB0, C1/0A20-0A35)
  BR_NAME_ROWS_SOURCE         = 0x94C0,   // [x] C1/01A9's copy of the name's 16 codes (MVN $94A0 -> $94C0, C1/01A9-01B4) before it blanks the two rows $94A0 / $94B0 and lays each code back, 00 ends
  BR_TECH_LIST                = 0x94D0,   // [CC/F38C[seat] + n] the seats' Tech menu lists, 20 entries each: a tech id, FC / FD the Double / Triple headers, FF end (CC/E342 fill, CE/E786 build)
  BR_TECH_LIST_SLOT           = 0x9551,   // [CC/F38C[seat] + n] parallel to TECH_LIST: the entry's record index in the seat's tech records (C1/0D62)
  BR_CURRENT_CHOOSER          = 0x95D5,   // the seat choosing a command (the ready queue's head), FF none (C1/35A3)
  BR_PENDING_LIST             = 0x95D6,   // [0..3] the seats that became ready and wait for their box, FF empty; $95DA counts them (C1/1B2E adds, C1/1B67 takes the head)
  BR_PENDING_COUNT            = 0x95DA,   // the seats in PENDING_LIST: C1/1B2E indexes the list with it and C1/1B3E INCs (the chime's frame), DEC at the dequeue (C1/1B9D) and the compaction (C1/1BB6)
  BR_MENU_SUBMODE             = 0x95DB,   // 0 command row / 1 Tech / 2 Item (C1/1C05)
  BR_CMD_CURSOR               = 0x95DC,   // [seat] the command row's cursor, 0 = Att (C1/1B37 from its memory $9916, C1/127B)
  BR_TECH_CURSOR              = 0x95DF,   // [seat] the Tech list's cursor row (C1/1B67 from $A863, C1/0D4D, C1/0E5A)
  BR_ITEM_CURSOR              = 0x95E5,   // the item list's cursor row 0..2; the record is ITEM_SCROLL + this (C1/1498, C1/17A1 / C1/17BF)
  BR_ITEM_SCROLL              = 0x95E6,   // the item list's scroll
  BR_TECH_SCROLL              = 0x95EB,   // [seat] the Tech list's top row (C1/1B67 from $A866, C1/0A88)
  BR_READY_QUEUE_OTHERS       = 0x95F1,   // READY_QUEUE_COUNT - 1, the queued PCs beside one (C1/056A `LDA $A6DE / DEC / STA $95F1`): non-zero lets a seat with a dual / triple show the Comb window (C1/0792)
  BR_AREA_SIDE                = 0x9604,   // the area test's side: 0 the enemies (3..10), else the PCs (0..2) (C1/265A, C1/271A)
  BR_AREA_ORIGIN              = 0x9605,   // the area test's combatant: the band's attacker end (C1/25A3), the radius's and the row's centre (C1/2701, C1/2332)
  BR_AREA_TARGET              = 0x9606,   // the area test's second combatant: the band's target end (C1/25AF; the cursor's enemy C1/219E, ACTION_TARGET C1/C799), 0 for the radius / row centred on AREA_ORIGIN (C1/C7B1)
  BR_AREA_SIZE                = 0x9607,   // the area test's size: the band's half-width / 8 (C1/25A3), the radius squared in 16 px units (C1/2797)
  BR_AREA_FAR_EDGE            = 0x9608,   // the band's variant: 0 puts the strip's second edge at the attacker's end, non-zero at the target's (C1/2606); 00 group 0B / 01 group 0C (C1/21A6, C1/2242), the enemy tech's byte $0E (C1/C7A3)
  BR_TARGET_SELECT_OPEN       = 0x9609,   // the target select is open (C1/12B6 INC, C1/157D DEC)
  BR_TARGET_ONE_HAND          = 0x960A,   // the select's list is one a single hand walks: STZ at the pass's head (C1/1F86), INC by the single-target group handlers (C1/20B4); C1/1A5B lets that hand move the battle windows out of its way
  BR_TARGET_HAND_PAGE         = 0x960B,   // the many-hands select's rotation: the next candidate index the hands show, three a pass after the first (C1/1AA2-1AAB reads), stored back at C1/1AF1-1AF8, 0 once it reaches 6
  BR_TARGET_HANDLER_OWNS      = 0x960C,   // bit 7: the group's handler lit its own targets (C1/27E8), so the pass's cursor walk is skipped (C1/15F4); C1/1F83 clears
  BR_TARGET_GROUP             = 0x960D,   // the target group: bit 7 the PC-window stash, low bits the handler (07 = enemies)
  BR_TARGET_SELECT_SEAT       = 0x960F,   // the seat the target pass runs for (word): C1/1F79 `LDA $95D5 / TAX / STX $960F`; the radius groups centre on it
  BR_TARGET_NONE_LIT          = 0x9613,   // FF: no entry of TARGET_HIGHLIGHT is lit, nothing to select (C1/1FCC-1FD9); 0 from C1/1F80. Vetoes a tech's open (C1/137C), cancels a select (C1/1564)
  BR_TARGET_CURSOR            = 0x9614,   // the target cursor, an index into TARGET_CANDIDATES
  BR_CMD_KIND_CHOSEN          = 0x9615,   // the chosen command's kind for the record's +2: 0 Att (C1/12AD STZ), 1 Tech (C1/12DC), 2 Item (C1/12F7); C1/16FD copies it into $93F0
  BR_POSE_STRIDE_LO           = 0x966E,   // [combatant] the pose window's stride per facing, low byte ($A2C8 the high): (E4:2600[next character] - E4:2600[character]) >> 2 (CC/EA07-EA10); C1/35F5 and C1/4293 multiply the facing by it (C1/00A7)
  BR_POSE_ARG_COMBATANT       = 0x9679,   // the pose builder's combatant: C1/1C4A / C1/1C55 LDX $9679 (stored by the walks C1/2EA1, C1/3430, the boot C1/34B7, the script C1/42A8); the NMI's script publish uploads that combatant (CF/E490)
  BR_POSE_ARG_POSE            = 0x967B,   // the pose the builder C1/1C4A is asked for: compared with PUBLISHED_POSE,X and stored there (C1/1C66); set by the walks (C1/2EEF, C1/3428), the boot ($A4DC, C1/34A7) and the script (C1/4304)
  BR_CELL_LAYOUT              = 0x967C,   // [combatant] the cell-layout type (CC/EA70)
  BR_PC_DWELL_TIMER           = 0x9689,   // [seat] the PC walk's dwell timer: DEC a visit (C1/2E20), at 0 PC_WINDOW_CURSOR steps and it reloads from the window's dwell byte x 5, at least 1 (C1/2ED2)
  BR_PC_WINDOW_CURSOR         = 0x968C,   // [seat] the PC walk's cursor in its pose window: +1 a step (C1/2EA6), FF restarts it -- a dead / doomed combatant (C1/2FCE), a changed status icon (C1/301F), the class-3 window 2B (C1/2E40)
  BR_ENEMY_DWELL_TIMER        = 0x9694,   // [slot] the enemy idle walk's dwell timer: DEC a visit (C1/3409), at 0 ENEMY_WINDOW_CURSOR steps and it reloads from the window row $9799 (C1/3471)
  BR_ENEMY_WINDOW_CURSOR      = 0x969C,   // [slot] the enemy idle walk's cursor in its pose window, 0..3: INC at a dwell's end, wrapping at 4 (C1/3462), back to 0 on a zero dwell (C1/3416)
  BR_PC_STAGE_REC_COPY        = 0x96A4,   // [5 * seat] the seats' staging records, the boot's copy of $29B0 x 15 (CE/E933-E93C), 5 bytes a seat: +0..+3 the position into $1D0C / $1D23 (CE/E944-E95D), +4 the pose into BOOT_POSE (CE/E965)
  BR_COMBATANT_FACING         = 0x96DB,   // [combatant] the combatant's facing 0..3 (ENEMY_FACING is this + 3): the boot zeroes the seats' (CE/E96B), the pose ladder and the pose builders multiply it by the stride (C1/35F0, C1/35F5)
  BR_ENEMY_FACING             = 0x96DE,   // [slot] the enemy's facing 0..3, C0:F700[bearing] (C1/37EF, C1/3DC1); the combatants' facing $96DB from +3; read per frame by the pose tick (& 3)
  BR_ENEMY_FACING_PUBLISHED   = 0x96E9,   // [slot] the facing the enemy's pose window was last built with: C1/3359 compares ENEMY_FACING with it, C1/336A `LDA $96DE,X / STA $96E9,X` publishes
  BR_BATTLE_FRAME_COUNTER     = 0x96F1,   // the fight's frame counter (32 bits; the frame service CF/E5EB adds 1): AI condition 06 passes when its low 24 bits reach the operand (C1/9045), AI op 0D's bit 08 zeroes those three bytes (C1/9E12)
  BR_PRESENT                  = 0x96F5,   // [combatant] present flag (CC/E63D)
  BR_ENEMY_STAGE_FLAGS        = 0x9700,   // [slot] the enemy record's flags byte E4:F604[10 * id] staged by the loader (CC/EB75): bit 7 -> $A5C5 / FRONT_ENTRY (CC/EB83), bit 2 -> $A08F (CC/EBA4)
  BR_CURSOR_OFFSET_X          = 0x9708,   // [combatant] the combatant's cursor offset X, added to FOOT_X by the target hand (C1/19C0) and, with $A003 set, by the number's origin (C1/5B4D): 00 for the PCs (CC/E3C7), E4:F605[10 * id] for an enemy (CC/EBB0 STA $970B,slot)
  BR_CURSOR_OFFSET_Y          = 0x9713,   // [combatant] the combatant's cursor offset Y, added to FOOT_Y by the target hand (C1/19CD) and, with $A003 set, by the number's origin (C1/5B4D): F0 for the PCs (CC/E3CA), E4:F606[10 * id] for an enemy (CC/EBB7 STA $9716,slot)
  BR_BOX_HALF_EXTENT_X        = 0x971E,   // [combatant] the body box's half-extent X: 08 for the PCs (CC/E3D0), E4:F607[10 * id] for an enemy (CC/EBBE STA $9721,slot); C1/285A / C1/286E take the mirror X -+ it into BOX_MIN_X / BOX_MAX_X
  BR_BOX_HALF_EXTENT_Y        = 0x9729,   // [combatant] the body box's half-extent Y: 08 for the PCs (CC/E3D0), E4:F608[10 * id] for an enemy (CC/EBC5 STA $972C,slot); C1/2883 takes the mirror Y - it into BOX_MIN_Y
  BR_ENEMY_SEGMENT_PHASE      = 0x9737,   // [slot] the enemy mover segment's phase 0..8: += ENEMY_SEGMENT_STEP per cadence (CF/F98F), 8 ends the segment (STZ ENEMY_SEGMENT_LIVE); the trig's multiplier of the segment's point
  BR_ENEMY_SEGMENT_PERIOD     = 0x9742,   // [slot] the enemy mover segment's cadence period, the reload of ENEMY_SEGMENT_COUNT (CF/F98F): the walk record E4:F609[10 * id] >> 4 (CC/EBCC-EBE0; = $973F + combatant, what op 07 reads C1/4F1A)
  BR_ENEMY_MOVE_MODE          = 0x974A,   // [slot] the enemy's live move mode: ENEMY_MOVE_REQ ($5E0D) goes live into it at C1/336A; the per-frame mode machine C1/3714 dispatches on it (0 = none, C1/371F)
  BR_ENEMY_MOVE_TARGET        = 0x9752,   // [slot] the mover's live target combatant, FF none: C1/3742 refreshes it from ENEMY_TARGET_REQ ($5E15) when they differ (C1/3745-374A)
  BR_BOX_MIN_X                = 0x975A,   // [combatant] the body box's left: the mirror X - $971E, clamped at 0 (C1/285A); C1/28B0 tests the boxes' overlap
  BR_BOX_MIN_Y                = 0x9765,   // [combatant] the body box's top: the mirror Y - $9729, clamped at 0 (C1/2883)
  BR_BOX_MAX_X                = 0x9770,   // [combatant] the body box's right: the mirror X + $971E, clamped at FF (C1/286E)
  BR_BOX_MAX_Y                = 0x977B,   // [combatant] the body box's bottom: the mirror Y + 8, or Y with $2989 bit 2 (C1/2897)
  BR_ENEMY_MOVE_BEARING       = 0x9786,   // [slot] the mover segment's bearing, 0x100 a full turn: latched from $DB (C1/3C85, C1/3DC1) with the facing C0:F700[bearing]; C1/3BCC reads it back
  BR_ENEMY_BEARING_LATCH      = 0x9791,   // [slot] the stored-bearing latch: set -> the handler reuses ENEMY_MOVE_BEARING and skips the recompute (C1/3A42, C1/3BC7); INC C1/3D28 (C1/38A7, C1/3BAA), STZ at the arms (C1/3BB4, C1/3D32, C1/3D42)
  BR_ENEMY_IDLE_DWELL         = 0x9799,   // [8 * slot + k] the enemy's idle window's eight frame dwells, copied from ptrB through CC/FBCE at the $5E0D -> $974A commit with ENEMY_IDLE_POSE; the pose tick's timer reloads from the row
  BR_ENEMY_IDLE_POSE          = 0x97D9,   // [8 * slot + k] the enemy's idle window's eight poses (ptrA[class base + facing * stride]), rebuilt with ENEMY_IDLE_DWELL at the $5E0D -> $974A commit; the walk publishes the entry under its cursor $969C
  BR_ENEMY_SEGMENT_COUNT      = 0x9819,   // [slot] the enemy mover segment's cadence countdown: CF/F98F DECs it while ENEMY_SEGMENT_LIVE, at 0 reloads from ENEMY_SEGMENT_PERIOD and steps the phase
  BR_ENEMY_ARRIVED            = 0x9829,   // [slot] the arrival latch: INC at class 4's settle (C1/3B40), tested and cleared by the re-acquire C1/3774-3796
  BR_ENEMY_SETTLE_VICTIM_X    = 0x9831,   // [slot] the victim's foot X recorded at the settle (C1/3B4F from $1D0C,Y); C1/377F compares it to see whether the victim moved
  BR_ENEMY_SETTLE_VICTIM_Y    = 0x9839,   // [slot] the victim's foot Y recorded at the settle (C1/3B55 from $1D23,Y); C1/3788 compares it
  BR_GROUP_MEMBER_CURSOR      = 0x9841,   // the walk group's member cursor into GROUP_MEMBERS: STZ at the dispatch (C1/3234), read C1/333D, INC per entry (C1/348C), 3 = ran out
  BR_ENEMY_ID_WORD            = 0x9853,   // [2 * slot] the enemy's id as a word (the loader's $8C/$8D, CC/EBFD-EC0B): the physical's config index (C1/4497), matched against E1:DE00 (CC/EC72)
  BR_POS_SUBMODE              = 0x986E,   // the position machine's sub-mode: C1/2986 dispatches JSR ($2D81 + 2 * it) (0-3 the nearest / farthest scans, 0E the range test C1/2B2B)
  BR_POS_SELF                 = 0x986F,   // the position machine's first combatant (X), the actor (C1/2986, C1/A4B9, C1/4A04)
  BR_POS_OTHER                = 0x9870,   // the position machine's second combatant (Y): the target, or the scans' cursor (C1/2986, C1/4A04)
  BR_RANGE_VERDICT            = 0x9872,   // the range test's verdict: 0 within, FF beyond (C1/2B2B)
  BR_POS_FOUND                = 0x9873,   // the position machine's answer: the scans' winning combatant (C1/29EC nearest PC, C1/2A34 farthest, C1/2A89, C1/2AD4), never reset -- no candidate leaves the old value; the AI resolvers (C1/A4C6..A74A) and the PC re-aim (C1/2F6F, C1/352D) read it
  BR_GRID_CLASS_RELAX         = 0x9875,   // set: the body-box probe C1/2926 passes the bit-7 tile class (C1/2963; modes 03 / 0C / 0F set it, C1/386D, C1/3EFA, C1/3DFD)
  BR_ACTION_SCRIPT_ENDED      = 0x9876,   // the action's script reached EndTech: op 01 INCs it (C1/4CF7 -> C1/4D00), the action loop waits on it (C1/40CE LDA / BEQ), STZ per action (CC/F0E9)
  BR_ANIM_SELECTOR            = 0x9877,   // the dispatched animation script's selector (C1/469A)
  BR_ANIM_SCRIPT_PTR          = 0x9878,   // the dispatched animation script's address in bank CD (word): CD:5FF0[2 * ANIM_SELECTOR] for an attack (C1/4535), CD:61F0[2 * it] for a tech (C1/46EF)
  BR_ANIM_SHEET_IDX_A         = 0x987A,   // the action config's byte +1: the first sheet of the effect load's slots 0-3 (C1/4836 -> CD/1323: FX_SHEET_CURSOR = it, $CACF = 0, $CAD0 = 4)
  BR_ANIM_SHEET_IDX_B         = 0x987B,   // the action config's byte +2: the first sheet of the effect load's slots 4-5 (C1/483D -> CD/1314: FX_SHEET_CURSOR = it, $CACF = 4, $CAD0 = 6)
  BR_ANIM_FX_PROGRAM          = 0x987C,   // the action config's byte +6: the effect (background) program to load, FF none -- the dispatcher's default (C1/431B); C1/4850 gates the third upload on it, C1/4833 loads it
  BR_ANIM_PACKET_IDX          = 0x987E,   // the action config's byte +3: the frame packet's index (D1:0060[2 * it] -> $987F, C1/486A)
  BR_ANIM_PACKET_PTR          = 0x987F,   // the action's frame packet in bank D1 (word): D1:0060[2 * ANIM_PACKET_IDX] (C1/47A2; D1:0000[..] for the PC physical, C1/4401); C1/486A decompresses it to $7E:2D00
  BR_ANIM_PALETTE_IDX         = 0x9881,   // the action config's byte +4: the effect palette table's index (-> ANIM_PALETTE_TBL, C1/4518)
  BR_ANIM_PALETTE_TBL         = 0x9882,   // the action's effect palette records in bank CD (word; anim op 60 C1/5D1D, the cycle CC/F214)
  BR_ANIM_SET_IDX             = 0x9884,   // the action config's byte +5: the animation set's index (-> ANIM_SET_PTR, C1/4524)
  BR_ANIM_SET_PTR             = 0x9885,   // the action's animation set in bank CE (word; C1/48EC `$A280 = $9885`)
  BR_OBJ_PALETTE_DEFAULT      = 0x9888,   // [combatant] the sprite palette the boot gives the combatant, which a flash puts back into OBJ_PALETTE (CC/EAAF, C1/5EA0); FF an empty enemy slot
  BR_ENEMY_TEMPLATE_PAL       = 0x988B,   // [slot] an enemy's OAM template attribute less 20: CC/EDF4 `LDA $988B,X / ADC #20` into the attribute bytes of its template groups at $11B0 (CC/EDFC-EE78); its one writer is the boot's fill (CC/E354)
  BR_RANGE_THRESHOLD          = 0x9893,   // the range test's threshold (word), a squared distance: the entry stubs C1/2AE3..2B3F load it (0640 = 40^2 C1/2AE3, 0010 C1/2B13, 0100 C1/2B1F, 0900 C1/2B2B), C1/2BA5 compares the sum with it -> RANGE_VERDICT
  BR_ENEMY_MODE_PASS_COUNT    = 0x9897,   // [slot] the mode machine's pass countdown: C1/3724 DECs it while the mode is not 0, at 0 reloads from ENEMY_MODE_PASS_PERIOD and runs the handler pass (C1/373B); the period + the slot at the boot (CC/EBFD)
  BR_ENEMY_MODE_PASS_PERIOD   = 0x989F,   // [slot] the mode machine's pass period, the reload of ENEMY_MODE_PASS_COUNT (C1/3729): CC:F544[((period >> 1) << 2) + (step >> 1)] of the walk record E4:F609[10 * id] (CC/EBE3-EBFA)
  BR_SEGMENT_LIVE_BY_COMBATANT = 0x98A4,   // [combatant] ENEMY_SEGMENT_LIVE indexed by combatant (= $98A7 - 3, enemies only): the death scan CF/FE33 `STZ $98A4,X` drops the corpse's segment, so CF/F98F never steps it again
  BR_ENEMY_SEGMENT_LIVE       = 0x98A7,   // [slot] the enemy mover's segment is mid-advance: 1 at a handler's arm (C1/3BB2, C1/3D30, C1/3E29, C1/3F4B), STZ at the settle (C1/3B40-3B5B) and C1/3CCF; CF/F98F steps it while set
  BR_ENEMY_SEGMENT_BASE_X     = 0x98AF,   // [slot] the mover segment's base X, the live X at its start (C1/3BE2, C1/3D49, C1/3E35): CF/F98F's X = it + trig(bearing + 40) * phase >> 8
  BR_ENEMY_SEGMENT_BASE_Y     = 0x98B7,   // [slot] the mover segment's base Y (C1/3BE2, C1/3E35): CF/F98F's Y = it + trig(bearing) * phase >> 8 (CF/F9C5)
  BR_ENEMY_SEGMENT_STEP       = 0x98C2,   // [slot] the enemy mover segment's phase step: the walk record E4:F609[10 * id] & 7 (CC/EBCC-EBE0; = $98BF + combatant, what op 07 reads C1/4F1A); CF/F98F adds it to ENEMY_SEGMENT_PHASE
  BR_BOOT_UPLOAD_STEP         = 0x98CA,   // the boot NMI's staged upload step: CC/E000 dispatches on it and each step INCs it (CC/E0A5, CC/E1AC, CC/E22A); the boot INCs it to start (CC/F058) and waits for 4 (CC/F05B); STZ at the bootstrap (CF/FB83)
  BR_ENEMY_TYPE_COUNT         = 0x98CC,   // [type 0..2] the enemies staged of each distinct id in ENEMY_TYPE_ID (CC/ECF4-ED00 from $80 / $82 / $84); the name rows' builder skips a 0 (C1/04E5)
  BR_ENEMY_TYPE_ID            = 0x98FF,   // [2 * type] the fight's distinct enemy ids, three words, FFFF unused: the loader appends each ENEMY_ID_WORD not listed yet (CC/ECCE-ECDF); x 11 into CC:6500 for the names (CC/ED10)
  BR_PUBLISHED_POSE           = 0x9907,   // [combatant] the pose published for the combatant's cells, FF none (C1/1C66)
  BR_ENEMY_PUBLISHED_POSE     = 0x990A,   // [slot] the enemies' part of PUBLISHED_POSE: the pose the enemy's sprite was last asked for, FF none
  BR_POSE_PUBLISH_COUNT       = 0x9912,   // the poses published this pass, the walk's upload budget (C1/1F75 INC, C1/2D9F STZ)
  BR_CMD_CURSOR_SAVED         = 0x9916,   // [seat] the seat's remembered command row (C1/1B37 into $95DC at the enqueue, C1/16A8 back at the confirm)
  BR_ITEM_ROW_DRAWN           = 0x991F,   // the item list's row as last drawn, FF = redraw the hand (C1/1905-193B)
  BR_ITEM_SCROLL_DRAWN        = 0x9920,   // the item list's scroll as last drawn, FF = redraw the arrows (C1/18B2, C1/1915)
  BR_POSE_VISIT_DEFERRED      = 0x9922,   // [combatant] the walk deferred this combatant's visit (INC C1/2E18 a seat while POSE_PUBLISH_COUNT is 1, C1/344C an enemy, = $9925 + slot): its group visits a flagged member first; the pose builder clears it (C1/1C5A STZ)
  BR_ENEMY_VISIT_DEFERRED     = 0x9925,   // [slot] the enemies' part of POSE_VISIT_DEFERRED: the walk passed this slot over and visits it first next time (C1/344C)
  BR_GROUP_MEMBERS            = 0x992D,   // [0..2] the walk group's three members in visit order, bit 7 = skip: built by the group's arm (C1/3252 seats, C1/32A5 3-5, C1/32FC 6, 7, FF), read through GROUP_MEMBER_CURSOR (C1/3341)
  BR_ATTACK_IN_MELEE_RANGE    = 0x9930,   // the physical attack's melee verdict: 1 at C1/49FF, STZ when the range test C1/2AE3 (40 px) says beyond (C1/4A29); C1/4394 picks the animation table on it
  BR_MENU_PASS_PHASE          = 0x9931,   // the phase counter behind MENU_PASS_REQ (CC/F0E6)
  BR_MENU_PASS_REQ            = 0x993A,   // the menu pass's request, raised by the frame service (CF/E745, C1/10E3)
  BR_SCHED_GROUP_SNAPSHOT     = 0x993B,   // SCHED_GROUP as bank C1 borrowed it: C1/10A4 snapshots, C1/10AC puts it back after the dispatch; the gate of the extra bump C1/3499 ($A4 != it and $A4 < 3)
  BR_OBJ_PALETTE              = 0x993C,   // [combatant] the OBJ palette field of the combatant's cells (CF/EB1E `$9930,X | $99A9,X`, X = combatant + 0C): 08 by the flash op 69 (C1/5DFA) and the death (CF/FE57), restored from $9888,X by op 6A (C1/5EA0)
  BR_DIGIT_PALETTE_STAGE      = 0x999F,   // [0..15] the popup digits' two palettes staged from D1:4D80 (CC/EF07-EF14): colours 0-3 of OBJ palette 0, then palette 4's at +8; ShowDamage copies them into CGRAM_LIVE $2300 / $2380
  BR_ROLE_HOME_X              = 0x99AF,   // [role 0..2] the actor's and the co-actors' foot X at the action's dispatch (CC/F1CC-F1E5 from $1D0C[ACTION_ROLES[k]]); the point resolver's modes 19-1B return it (C1/77DA)
  BR_ROLE_HOME_Y              = 0x99B2,   // [role 0..2] the actor's and the co-actors' foot Y at the action's dispatch (CC/F1CC-F1E5 from $1D23[ACTION_ROLES[k]]); the point resolver's modes 19-1B (C1/77DA)
  BR_OBJ_PRIORITY             = 0x99B5,   // [combatant] the cells' OAM priority (CF/EB1E; default $A5E3 CC/E3F9, script ops D9 / DA C1/753A, 0 = the corpse CD/2B5C)
  BR_TARGET_CANDIDATES        = 0x99C0,   // [0..10] the eligible targets, FF-padded (C1/27C5)
  BR_AREA_TEST_KIND           = 0x99CC,   // the area test's handler index: C1/C741 stores the tech's $3D, C1/1FDD dispatches through C1/1FEA (0 / 4 the band C1/25A3, 1 / 2 the radius C1/2701, 3 / 5 C1/23A4, 6 the row C1/2332)
  BR_FLEE_TRIGGER             = 0x99CD,   // the run-away trigger (word): +1 every frame L+R stay held past 120 (CF/E72A INC); non-zero starts the flee (C1/81F3)
  BR_RUN_HOLD_FRAMES          = 0x99CF,   // the frames L+R have been held, a word (CF/E715 INC, CF/E732 and C1/1083 STZ)
  BR_CANT_FLEE_POSTED         = 0x99D1,   // the can't-run box was posted for this hold: C1/1089 tests, C1/108E INC; CF/E732 clears it with RUN_HOLD_FRAMES when L+R are released
  BR_ARENA_KIND               = 0x99D2,   // the boss arena's kind from E1:DE00, 0 none (CC/EC90; CD/0052); bit 7 set by the death program's 80 11 (CD/2B27)
  BR_ARENA_CGRAM_FIRST        = 0x99D3,   // the arena's first colour: the E1:DE00 kind word's high byte (CC/EC90), the CGRAM range's start (CD/2B27, C1/5EB0)
  BR_CONFIRM_FIFO             = 0x99D4,   // [0..3] the confirmed commands' actors, FF empty (C1/16D5, C1/8592)
  BR_CONFIRM_FIFO_DEPTH       = 0x99D8,   // the entries in CONFIRM_FIFO
  BR_STATUS_SCAN_CURSOR       = 0x99D9,   // the combatant the status scan C1/305C is on (wraps 11 -> 3 with INC $A102; C1/411D saves it)
  BR_PC_REAIM_FOUND           = 0x99DA,   // [seat] the enemy the seat's re-aim scan found: `$99DA,X := $9873` after the nearest scan (C1/2F54-2F72, its only reference)
  BR_ATB_GAUGE_TIMER          = 0x99DD,   // [seat] the HUD's copy of ATB_TIMER (C1/8290), what the gauge builder reads (C1/0703, C1/0754)
  BR_ATB_WAIT_FREEZE          = 0x99E0,   // the Wait mode's live gate on the ATB (C1/1C08)
  BR_ATB_MODE                 = 0x99E1,   // ($2990 & 40) ^ 40: 0 Active, 40 Wait (CC/E387)
  BR_STRIP_UPLOAD_REQ         = 0x99E2,   // the NMI's request to upload the strip frame $0B40 to VRAM $7A00 (CF/E37F, STZ CF/E3C0); a flag, not a count
  BR_TECH_LIST_TEXT           = 0x99E3,   // [2 * cell] the Tech list's text image, 0x500 bytes of tile + attribute: 00 / 29 at the boot (CC/E4BA-E4C9), built by C1/0A88 -> C1/0B0B from TECH_LIST; the head copies 0x180 into $A6E1 (C1/0C86-0C96)
  BR_TECH_CURSOR_REC          = 0x9EE3,   // [0..6] the Tech list's 7-byte record under the cursor, FF a header / empty entry; byte 0 the tech id (C1/0D4D, C1/0DB0)
  BR_TEXT_POST_DMAP           = 0x9EEA,   // the strip text post's DMA parameter byte, 01 (slot 0 of the NMI's DMA records; CF/FD02 / FD36 / FD6A write it, CF/E334 reads)
  BR_TEXT_POST_BBAD           = 0x9EF0,   // the strip text post's B-bus register, 18 = VMDATAL (CF/E334's record, slot 0)
  BR_TEXT_POST_SRC_LO         = 0x9EF6,   // the strip text post's source address, low byte (slot 0 of the NMI's DMA records; $9EFC high, $9F02 bank): $00:0CC0 (CF/FD13), $7E:A6E1 (CF/FD47), $00:0E80 (CF/FD7B); CF/E334 DMAs $180 to VRAM $7820 while $A0
  BR_TEXT_POST_SRC_HI         = 0x9EFC,   // the strip text post's source address, high byte (CF/E334's record, slot 0)
  BR_TEXT_POST_SRC_BANK       = 0x9F02,   // the strip text post's source bank: 00 ($0CC0 CF/FD13, $0E80 CF/FD7B) or 7E ($A6E1 CF/FD47) (CF/E334's record, slot 0)
  BR_TEXT_POST_SIZE_LO        = 0x9F08,   // the strip text post's DMA size, low byte: 80 of $0180 (CF/E334's record, slot 0)
  BR_TEXT_POST_SIZE_HI        = 0x9F0E,   // the strip text post's DMA size, high byte: 01 of $0180 (CF/E334's record, slot 0)
  BR_TEXT_POST_VRAM_LO        = 0x9F14,   // the strip text post's VRAM address, low byte: 20 of $7820 (CF/E334's record, slot 0)
  BR_TEXT_POST_VRAM_HI        = 0x9F1A,   // the strip text post's VRAM address, high byte: 78 of $7820 (CF/E334's record, slot 0)
  BR_HUD_LAYOUT               = 0x9F20,   // the HUD's layout from the config: CC:FBC5[$2992] (CC/E391-E399); the builders branch on it (C1/02AD headers, C1/0658 / C1/0689, C1/06D4 every bar at once when 1, C1/05B1)
  BR_ATB_BAR_MAX              = 0x9F22,   // [seat] the gauge's maximum (the timer's last load)
  BR_SEAT_HAS_DOUBLE          = 0x9F25,   // [seat] 1: the seat has a Double tech (its tech record slot 10, +$46, >= 0; CE/E755-E77E): the list gets the FC header and the duals
  BR_SEAT_HAS_TRIPLE          = 0x9F28,   // [seat] 1: the seat has a Triple tech (its tech record +$7E >= 0; CE/E755-E77E): the list gets the FD header and the triple
  BR_HP_READABLE_BY_COMBATANT = 0x9F29,   // [combatant] ENEMY_HP_READABLE indexed by combatant (= $9F2C - 3, enemies only): the target hand's `LDA $9F29,Y` with Y = the target $A64E (C1/1A00) lets it post the enemy's HP when SCOPE_WEARERS
  BR_ENEMY_HP_READABLE        = 0x9F2C,   // [slot] (the enemy block's +1A & 02) ^ 02 (FD/B0FB-B10C): non-zero lets the target hand post the enemy's HP when SCOPE_WEARERS (C1/19F7 reads it as $9F29,Y by combatant)
  BR_SCOPE_WEARERS            = 0x9F34,   // the seats wearing a SightScope (A4) or Relic (B8) at $5E57 + 80 * seat (CC/F034-F055 INC, STZ FD/B0F8); non-zero lets the target hand show an enemy's HP (C1/19F7)
  BR_ITEM_PICKED_ID           = 0x9F35,   // the id of the item confirmed in the list: ITEM_STAGE's +0 (C1/14B6); the confirm puts it in the command record's +6 ($84, C1/1694)
  BR_ITEM_PICKED_REC_OFS      = 0x9F36,   // the picked item's record offset in ITEM_STAGE, 5 * row (word; C1/14C2 STX); the confirm's `LDX $9F36 / DEC $1583,X` takes one (C1/1685)
  BR_CMD_REC_KIND_BITS        = 0x9F38,   // [seat] the bits the confirm ORs with 80 into the command record's +1 (C1/16F7 `ORA $9F38,Y`): 00 Att (C1/162E), 20 Tech (C1/167F), 40 Item (C1/1690); the enqueue clears the head's (C1/1B6D STZ)
  BR_OBJ_PRIORITY_DEFAULT     = 0x9F3B,   // [combatant] OBJ_PRIORITY's restore copy: OBJ_PRIORITY_BASE at the boot (CC/E3F9-E406); script op DA puts it back into $99B5 (C1/7579-7595)
  BR_OAM_PALETTE_BITS         = 0x9F46,   // the palette field ORed into the shadows' (CF/EA8A) and OAM entries 0-3's (CF/E6AA) attributes; 02 at the boot (CC/E37D), op C9 flips bit 3 (CD/1B8B)
  BR_CELL_OFFSET              = 0x9F47,   // [16 * combatant + 4 * cell] a cell's signed dx (word) and, at +2, dy (word), from the pose record: C1/1F5F-1F73 (sign-extended bytes); the compose adds the foot (CF/EB37-EB44)
  BR_HIDDEN                   = 0x9FF7,   // [combatant] hidden: bit 7 no body / untargetable (op 5E), else no cells (op 29)
  BR_LINK_MASTER_SLOT         = 0xA002,   // the enemy slot the linked parts follow: the last slot whose record +4 has bit 3 (CC/EB86-EB92, with INC $AA63); the link CF/F9D3 places every present enemy at its foot + $AA64 / $AA6C
  BR_POPUP_AT_CURSOR_OFFSET   = 0xA003,   // [combatant] the number's origin adds CURSOR_OFFSET_X / Y to the foot (C1/5B4D `LDA $A003,Y / BNE`, its only reader): INC for an enemy whose record E4:F604[10 * id] has bit 5 (CC/EB95-EBA3 INC $A006,slot)
  BR_ACTION_ACTIVE            = 0xA013,   // an action's window is open: the tick holds (C1/40A6 INC, C1/41B4 STZ)
  BR_ACTION_ROLES             = 0xA014,   // [role 0..10] the action's roles as combatants: 0 the actor, 1-2 the co-actors, 3 the primary target, 4.. the other targets, FF-terminated (CC/F156-F1C9)
  BR_DEATH_BITS_BY_COMBATANT  = 0xA01D,   // [combatant] ENEMY_DEATH_BITS indexed by combatant (= $A020 - 3, enemies only): the death routine's `LDA $A01D,X / AND #01` with X = DEATH_COMBATANT takes CD/0E05 with 38 (CD/0083-0090)
  BR_FX_BLOCK_UPLOADS         = 0xA01F,   // counts the effect-block uploads the NMI makes: INC after each `JSL D1E8D9` (CD/0644-0648); never read
  BR_ENEMY_DEATH_BITS         = 0xA020,   // [slot] the enemy block's +1A & 03 staged at the boot (FD/B121-B13E `LDA $5E47,X / AND #03 / STA $A020,Y`); the death reads bit 0 as $A01D,combatant: set takes CD/0E05 with 38 (CD/0083-008E)
  BR_COMPOSE_HELD             = 0xA028,   // the OAM compose is held: the NMI copies $CD29 (program op DE) into it (CD/09B5); CF/E764 skips the compose, C1/4269 the script's pose pass, CD/09A5 the line-64 wait
  BR_DIVIDE_IN_PROGRESS       = 0xA029,   // the 16 / 8 divide C1/00D7 is using the hardware divider: INC at its entry (C1/00D7), STZ at its end (C1/0109); set, the NMI's D1/FE71 puts the dividend / divisor $79-$7B back into $4204-$4206
  BR_TECH_LIST_COUNT          = 0xA02A,   // [seat] the entries in the seat's TECH_LIST up to the first FF, headers included, 0x14 at most (the list build CE/E786); the cursor's down stops at it (C1/13F4)
  BR_POS_MIRROR_X             = 0xA039,   // [combatant] the position machine's copy of a foot X ($1D0C), what its metric reads (C1/2986, C1/2B49); entry 0B a scratch point (C1/3B24)
  BR_POS_MIRROR_Y             = 0xA050,   // [combatant] the position machine's copy of a foot Y ($1D23) (C1/2986, C1/2B49); entry 0B a scratch point (C1/3B24)
  BR_FX_FRAME_CELLS           = 0xA05B,   // [frame] the cells of an effect frame: 0 at the frame's start (C1/495E), INC per cell (C1/49D7) by the frame builder C1/4949; the draw CF/EF21 loops on it
  BR_ARENA_ROTATE_ON          = 0xA08B,   // op 6B found a target that is the arena's part with OBJ palette 08 (C1/5EED-5F06 INC): the frame service rotates the arena's colours ARENA_CGRAM_FIRST.. (CF/E634); STZ by op 6D (C1/5F9D)
  BR_ARENA_PART               = 0xA08C,   // [combatant] the combatant is the part of the boss the arena draws: the enemy record's +4 & 04 (CC/EBA4 STA $A08F,slot); the death takes the dissolve arm (CD/0062), flashes go to the BG (C1/5DEA), op 6B's scan (C1/5EED)
  BR_DEMO_ABORT_LATCH         = 0xA097,   // the demo battle's button latch ($2989 bit 5): 1 once any of $4218 | $4219 is held (CF/E6EA); while set INIDISP walks down a step a frame to the exit (CF/E6EF-E705)
  BR_PC_REAIM_LATCH           = 0xA098,   // the PC re-aim's round-robin latch (C1/2F22; writers C1/2F3A, C1/2F41): a seat whose timer expired arms itself as seat | 80 when nothing is armed; the latched seat clears bit 7 and re-aims at the nearest enemy
  BR_TECH_ROWS_READY          = 0xA099,   // the Tech window's three rows have been checked and greyed (1 at C1/103A, after C1/0F7E-100B); 0 at the list's open (C1/12CB); A confirms only with it set (C1/1369)
  BR_PARTY_WINDOW_SHOWN       = 0xA09A,   // the bottom window shows the party for a PC-side target select: INC when the select stashes the submenu (C1/1FB6), STZ at the cancel / confirm and at every command pass (C1/1184, 12C8, 12F2, 1589, 16D7, 1BF9); non-zero keeps the seat refresh from the gauges-only path (C1/05AC)
  BR_EQUIP_STOLEN             = 0xA09B,   // [seat] the character's equipment is stolen: $7F00B4[character] when $7F00BA bit 0 (CF/FBB8); no weapon pose, not a target (C1/205F)
  BR_EQUIP_STOLEN_GATE        = 0xA0A6,   // $7F00BA & 01 at the bootstrap (CF/FBB8-FBBE, its only reference): set -> EQUIP_STOLEN,seat is staged from $7F00B4[character]
  BR_CMD_VETO_FLAGS           = 0xA0A7,   // the Tech / Item veto: ($7F00BA & 02) ^ 02 at the bootstrap when EQUIP_STOLEN_GATE (CF/FBDE), |= 80 for an enemy id E1:DE00 lists with kind 3 (CC/ECA5-ECAA); bit 0 refuses the Tech list (C1/12BC AND #01), any bit the Item list (C1/12ED LDA / BNE), and non-zero skips a status record of class FF instead of class 03 (C1/3002-300B)
  BR_TARGET_DELISTED          = 0xA0A8,   // [combatant] out of the target lists: fallen or doomed (the status scan C1/2FC9), dying (CF/FE2D); cleared by C1/30A4
  BR_SCRIPT_MASK_WORD2        = 0xA0B3,   // ACTION_HDR_FLAGS & 40 (C1/4093): non-zero makes the script loader skip word 1's tracks (C1/4566) and take the header's word 2 (C1/458F), then clears it (C1/4749)
  BR_LOOT_PENDING             = 0xA0B5,   // [seat] 1: the seat's Charm took an item (C1/BC34-BC3B, X = CURRENT_ACTOR): the menu pass's first step CF/FAE2 hands the highest flagged seat's record $A0B8 + 8 * seat to the bag and clears it (CF/FB41)
  BR_LOOT_REC                 = 0xA0B8,   // [8 * seat] the item the seat's Charm took, for the bag: +0 the id, +1 CC:1BB5[id - BC], +2 the item's flags & 7F, +3 the count 1 (FD/B6EA-B70D); CF/FAE2 merges the LOOT_PENDING seat's into ITEM_STAGE (CF/FAF7)
  BR_ITEM_LIST_REDRAW_REQ     = 0xA0D0,   // the item list must be redrawn: INC when the bag changed under an open list (CF/FB61, chooser up and MENU_SUBMODE 2); the item pass redraws and clears it (C1/148D -> C1/154B, STZ C1/155B)
  BR_SEAT_LOCKED              = 0xA0D1,   // [seat] the seat's lock latch: alive with status +1E bit 3 (the rebuild C1/B0B6, every iteration); greys its techs (the row check C1/0F7E-100B) and fails a tech's participant (C1/D764)
  BR_CMD_CURSOR_MEMORY        = 0xA0D4,   // $2991 & 40 (CC/E39C)
  BR_LIST_CURSOR_MEMORY       = 0xA0D5,   // $2991 & 80 (CC/E39C)
  BR_TARGET_ROW_DRAWN         = 0xA0D7,   // the party row a stashed target select last lit, FF none: C1/0554 compares TARGET_HIGHLIGHT with it and repaints when they differ; only FF is ever stored (C1/127B-127D, every command A), so each pass with a lit row repaints
  BR_TECH_ID_MEMORY           = 0xA0D8,   // [seat] the tech the seat last confirmed, TECH_CURSOR_REC's byte 0 (C1/1650-1653): kept with the cursor memories across battles ($2C7F: CC/E8F4 in, CF/FC9B out)
  BR_CONFIG_SKILL_INFO        = 0xA0DB,   // Config's Skill/Item Info: $2990 & 80 (CC/E3AC); bit 7 -> the Tech head posts the tech's description in the top box (C1/0E8D `LDA $A0DB / BPL`)
  BR_POPUP_ALT_CURVE          = 0xA0DC,   // [combatant] the combatant's popup row rises on D1/5E49 instead of D1/5E10 (CF/E794 LDA $A0DC,Y / BNE): set by ShowDamage from the record's kind (C1/5BA1), cleared per action (CC/F097)
  BR_POPUP_RISE_STEP          = 0xA0E7,   // [combatant] this frame's popup rise: D1:5E49[POPUP_ANIM_STEP] where POPUP_ALT_CURVE, else D1:5E10[it] (CF/E792-E7AD); added to the row's four OAM Y bytes $922E + 16 * combatant + 4 * k (CF/E7B2)
  BR_WALKERS_HELD             = 0xA0FD,   // raised at an action's open (C1/4058 INC), cleared by the main loop's head (C1/1073): the walkers' stepper CF/EFB4 holds while set
  BR_OUTCOME_STAGED           = 0xA0FE,   // the battle's end is staged (victory C1/3571, defeat C1/3551 INC): with ACTION_ACTIVE it gates the OAM pass CF/EDC5
  BR_FROG_SEAT_X5             = 0xA0FF,   // Frog's (character 4's) seat x 5 (word): CC/E604 STX the seat, CC/E64D-E656 x5; C1/0FE7 LDX it for $1C48,X, the seat's weapon, which must be 42 for tech 74
  BR_OBJ_PALETTE_FLIPPED      = 0xA101,   // set while program op C9 has flipped the OBJ palette bit 3 (CD/1B78 INC with the EOR #08s), STZ by op E1's swap back (D1/E70A): the bracket pulse reads OAM_PALETTE_BITS ^ 08 (CF/E5BA), the status colour cycle holds (CF/E7E0)
  BR_STATUS_SCAN_WRAPPED      = 0xA102,   // the status scan C1/305C went round every combatant: INC when STATUS_SCAN_CURSOR wraps 11 -> 3 (C1/3070); the action close loops on it (C1/411D STZ, C1/4127 BEQ)
  BR_PC_POSE_CLASS_SHOWN      = 0xA103,   // [seat] the STATUS_POSE_CLASS the seat's pose window was last built for: C1/2EF2 `LDA $A440 / CMP $A103,X`, a change stores it and publishes (C1/2EFC)
  BR_DEFEAT_TEARDOWN          = 0xA10E,   // the defeat's teardown runs: 1 from the defeat check (C1/8146-814B, after the queue teardown C1/B7F2), STZ C1/815C before the staging C1/354D; the main loop's head skips on it (C1/106E)
  BR_HP_GREY                  = 0xA10F,   // the HP being drawn is grey: 1 for a fallen seat, and while HUD_BLINK_PHASE is up for one at or under an eighth (C1/034E-0378, C1/05FB-0625; C1/03B5 picks the attribute)
  BR_HUD_BLINK_PHASE          = 0xA110,   // the low-HP blink's phase 0 / 1: EOR #01 each time HUD_BLINK_COUNT runs out (CF/E58A-E599); the strip's digits read it (C1/0620)
  BR_HUD_BLINK_COUNT          = 0xA112,   // the low-HP blink's countdown: DEC a frame, at 0 reload 0C and flip the phase $A110 (CF/E58A-E599); 08 at the boot (CC/E378)
  BR_SLOT6_FOLLOWS_SLOT0      = 0xA113,   // 04 when an enemy's id is in E1:DE00 with kind 4, else 00 (the loader's $82, CC/EC87-ECAF): non-zero makes combatant 9 take combatant 3's OBJ palette every frame (CF/E59C: $9945 = $993F) and its shake's draw offsets (CF/F3A2-F3B6: $A4AD = $A4A7, $A4B8 = $A4B2)
  BR_CMD_X_SHORTCUT           = 0xA114,   // the X shortcut chose Att from the command row (C1/118F-11A5 INC, only with CMD_CURSOR_MEMORY): the confirm then leaves CMD_CURSOR_SAVED alone (C1/16A8) and clears it (STZ C1/16D4)
  BR_MAGUS_SEAT               = 0xA115,   // Magus's (character 6's) seat (word, CC/E60B STX); the Comb label's gate reads it: another seat with READY_QUEUE[it] bit 7 (C1/07AE-07BB)
  BR_MAGUS_IN_PARTY           = 0xA117,   // INC when character 6 (Magus) is seated (CC/E60F-E612); 0 lets the Comb label through without the MAGUS_SEAT test (C1/07A2)
  BR_SEAT_TILES_UPLOAD_COUNT  = 0xA118,   // the NMI's countdown to the seats' tile upload (CF/E510-E585: at 0 the seats' tile buffers go up); 2 at the action's close (C1/41AF)
  BR_PC_DOOMED                = 0xA119,   // [seat] the action's damage takes the seat's HP to 0 (C1/41BE, stores C1/4204); read by the status scan (C1/2FBF, C1/2FF1)
  BR_ANIM_PLAY_MODE           = 0xA124,   // [combatant] how the combatant's animation plays: 0 it has ended, 1 once (C1/4D5F, C1/4E41); the first of the animation player's twelve columns of eleven bytes, cleared together at an action's start (CC/F07D)
  BR_ASC_BLINK_COUNT          = 0xA17C,   // [combatant] op 6C's blink countdown: DEC a visit (C1/5F3E), at 0 reloads the operand and flips ASC_BLINK_ON (C1/5F43, C1/5F74)
  BR_ASC_BLINK_ON             = 0xA187,   // [combatant] op 6C's blink phase, EOR #01 at each reload (C1/5F4A, C1/5F7B): 1 runs op 69's flash body (C1/5DDC), 0 restores
  BR_AFTERIMAGE_ON            = 0xA192,   // [combatant] the afterimage trail is on: 3 by op A4, 0 by op A5 (C1/696E-6970); the recorder CF/ED18 and the draw CF/E92C ($A186 + cmb + 0C) run on it
  BR_MOVER_DONE               = 0xA19D,   // [combatant] the combatant mover's finished flag (set by the service CF/F045.., cleared at the arm C1/6D92; the op's revisit reads it)
  BR_FX_OBJ_ANIM_MODE         = 0xA1A8,   // [object] an effect object's animation mode: 0 off, 1 once, 2 loop (C1/4E03; CC/F33E ends it)
  BR_FX_OBJ_DWELL             = 0xA1B0,   // [object] an effect object's frame dwell countdown (CC/F306 load, CC/F278 DEC; drawn while non-zero, CF/EF13)
  BR_FX_OBJ_FRAME_CURSOR      = 0xA1B8,   // [object] an effect object's animation record cursor: FF at the arm (C1/4E0C), +1 per record (CC/F2D3-F2E4), FF again when a loop restarts (CC/F348)
  BR_FX_OBJ_PLAY_LATCH        = 0xA1C0,   // [object] op 03's visit latch (C1/4E78): 0 -> arm mode 1, show the object and INC; later visits stay while FX_OBJ_ANIM_MODE, then clear it and hide the object
  BR_FX_OBJ_ONCE_LATCH        = 0xA1C8,   // [object] ops 04-06 / 26's visit latch: 1 (C1/4EFF) or op 26's nn (C1/57EB) at the arm, 0 when the animation ended; while set the service switches the object off when its cursor wraps (CC/F2DB)
  BR_FX_OBJ_SHOWN             = 0xA1D8,   // [object] an effect object is shown (ops 6E / 6F all, 70 / 71 the track's, C1/5FC3 INC; CF/EDDF)
  BR_FX_MOVER_DONE            = 0xA1E0,   // [object] an effect object's mover finished flag (CF/F68D, CF/F6D8; the op's revisit C1/6F1A)
  BR_ASC_POSE_PTR             = 0xA1E8,   // [2 * combatant] the script's working pose pointer for its track's combatant ($A014,track) (word): the window base POSE_WINDOW_PTR's word (C1/4D2C), += operand * 4 (C1/4D53-4D56), read with the cursor (C1/42F9); the seats' ladder keeps its own in entry 0 (C1/2E56-2E81)
  BR_ASC_DWELL_PTR            = 0xA1FE,   // [2 * combatant] the script's working dwell pointer for its track's combatant ($A014,track) (word): the base POSE_DWELL_PTR's word (C1/4D38), += operand * 4 (C1/4D4A-4D4D), read with the cursor (C1/42C9); the seats' ladder keeps its own in entry 0 (C1/2E62-2E78)
  BR_FX_OBJ_ANIM_BASE         = 0xA220,   // [2 * object] an effect object's animation base in bank CE (word): FX_ANIM_START[2 * k] at the arm (C1/4DF4-4DFD); the service's record = it + cursor * 4 + facing * group length * 4 (CC/F2E7-F2F2)
  BR_FX_OBJ_FACING            = 0xA230,   // [object] an effect object's facing, C0:F700[heading] (op 72 C1/604B, C1/6AA7; the animation's group CC/F2AB)
  BR_FX_OBJ_ANIM_GROUP_LEN    = 0xA238,   // [object] the facing-group length of an effect object's animation: FX_ANIM_GROUP_LEN[k] at the arm (C1/4DE2-4DE8); the service multiplies the facing by it << 2 (CC/F2BD-F2C4, CC/F365)
  BR_FX_OBJ_X                 = 0xA240,   // [2 * slot] an effect object's screen X (word)
  BR_FX_OBJ_Y                 = 0xA250,   // [2 * slot] an effect object's screen Y (word)
  BR_FX_OBJ_FRAME_DX          = 0xA260,   // [2 * object] an effect object's frame offset X (word): the animation record's byte 1 sign-extended (CC/F30B-F319); the cells and the point resolver add it to FX_OBJ_X (C1/77EC)
  BR_FX_OBJ_FRAME_DY          = 0xA270,   // [2 * object] an effect object's frame offset Y (word): the animation record's byte 2 sign-extended (CC/F31C-F32A); added to FX_OBJ_Y (C1/77EC)
  BR_FX_ANIM_START            = 0xA280,   // [2 * anim] the action's sixteen animation starts in bank CE (word): [0] = ANIM_SET_PTR (C1/48EC-48EF), the next after each closing record (C1/492F-4932); the object arm copies one to FX_OBJ_ANIM_BASE (C1/4DF4)
  BR_FX_ANIM_GROUP_LEN        = 0xA2A0,   // [anim] the animation's facing-group length in records, 0 when it has no groups: counted to the record with bit 6 alone (C1/491A), 0 at a plain close (C1/4906-490D); the object arm copies it to FX_OBJ_ANIM_GROUP_LEN (C1/4DE5)
  BR_RESOLVED_POINT_X         = 0xA2B0,   // the point resolver's X (C1/762E, JSR ($79D3 + 2 * mode)): a mover's goal (word, read 8-bit)
  BR_RESOLVED_POINT_Y         = 0xA2B2,   // the point resolver's Y (C1/762E)
  BR_ASC_FACING_LATCH         = 0xA2B4,   // the facing op 72's mode table C1/75CC last resolved (C1/75DF, C1/7606, C1/760E, C1/762A STA): op 72 stores it as the track's facing whatever the mode (C1/6006, C1/6029, C1/604E LDA), so a point mode puts back the last one
  BR_MOVE_MODE_DISPATCHED     = 0xA2B5,   // the enemy move mode the walk is dispatching (C1/3752 STA, its only writer): the class handlers branch on it (10 C1/3B1D, 0D C1/3CC8, 0E C1/3BF7, 0A C1/3E79)
  BR_ASC_TRACK_OBJECT         = 0xA2B6,   // the effect object of the track the script runner is on: 0 then k for track 8 + k (C1/4C14-4C92); every effect-track op indexes its object's arrays with it (C1/4DDF LDY, C1/5652, C1/6144 LDX ..)
  BR_FX_OBJ_FACING_LAST       = 0xA2B8,   // [object] FF at the object's arm (C1/4E10), its only store: the step takes FX_OBJ_FACING when it differs from this byte (CC/F2AB-F2B3), the same value either way
  BR_FX_OBJ_FRAME             = 0xA2C0,   // [object] an effect object's frame on show: the animation record's byte 0 & 1F, | 80 on the ending record, | 20 the one-cell frames (CC/F34D-F361); the draw takes it & 3F into CC:F7C0 (CF/EF1B)
  BR_POSE_STRIDE_HI           = 0xA2C8,   // [combatant] the high byte of the pose window's stride (low at $966E): (the next character's E4:2600 pose pointer - its own) >> 2, staged with the boot's pose records; C1/35F5 reads the pair as $A7/$A8
  BR_FX_FRAME_ROW_MASK        = 0xA2D3,   // [row] the effect frame builder's row masks, header & 0F of them from the stream (C1/497E-4988): each set bit, MSB first with the ASL written back, takes one cell (C1/4997-499B)
  BR_MOVER_RATE_COUNT         = 0xA2EB,   // [combatant] the combatant mover's rate countdown (CF/EFC9 DEC, reload $A2FE)
  BR_FX_MOVER_RATE_COUNT      = 0xA2F6,   // [object] an effect object's mover rate countdown (CF/EFF9 DEC, reload $A309)
  BR_MOVER_RATE_RELOAD        = 0xA2FE,   // [combatant] the combatant mover's rate: the reload of MOVER_RATE_COUNT (CF/EFCE); CC/F5BC[speed op] (ops 08-0F), $973F by op 07 (C1/4F1A), 1 by op D8 (C1/74B4)
  BR_FX_MOVER_RATE_RELOAD     = 0xA309,   // [object] an effect object's mover rate: the reload of FX_MOVER_RATE_COUNT (CF/EFFE); CC/F5BC[speed op] by ops 08-0F (C1/4FAC)
  BR_MOVER_DISTANCE           = 0xA311,   // [combatant] a combatant's distance along its heading: += MOVER_SPEED a step (CF/F1B8-F1BF), the foot = MOVER_BASE + trig(MOVER_HEADING, it); 0 at the arms (C1/527B, C1/6790, C1/6A0E) (= FX_MOVER_DISTANCE - 11)
  BR_FX_MOVER_DISTANCE        = 0xA31C,   // [object] an effect object's distance along its heading: += FX_MOVER_SPEED a step (CF/F640-F64C), the point = the base + trig(heading, it); 0 at the arms (C1/6ABE, C1/72D3, C1/537C)
  BR_MOVER_SPEED              = 0xA324,   // [combatant] the combatant mover's speed: CC/F4BC[speed op] by ops 08-0F (C1/4F79), $98BF by op 07 (C1/4F1A); the step's `$A311 += $A324` (CF/F1B8), the orbit's angle step (C1/6D5C)
  BR_FX_MOVER_SPEED           = 0xA32F,   // [object] an effect object's mover speed (C1/4FAC by ops 08-0F; CF/F640 `$A31C += $A32F`)
  BR_MOVER_LIVE               = 0xA337,   // [combatant] the combatant's mover is running: the service CF/EFC4 steps it (C1/6DAD set, C1/7235 STZ)
  BR_FX_MOVER_LIVE            = 0xA342,   // [object] an effect object's mover is running (C1/6F13 set, C1/6F22 STZ; CF/EFED's gate)
  BR_MOVER_HEADING            = 0xA34A,   // [combatant] the heading a combatant's forward mover steps along: HEADING at the arm (C1/69EA-69ED `$A34A,Y = $A5AA,Y`, C1/6B1A); the step's trig angle (CF/F1C4, CF/F1D2), point mode 17's (C1/7760) (= FX_OBJ_HEADING - 11)
  BR_FX_OBJ_HEADING           = 0xA355,   // [object] an effect object's heading, the bearing $DB (C1/6AA7 `$A355 = $A5B5`, C1/71AA)
  BR_MOVER_BASE_X             = 0xA35D,   // [combatant] a combatant's move base X: FOOT_X at the arm (C1/707D, C1/513C, C1/62CF, C1/69FB); the steppers put the foot at the base + the travelled offset (CF/F068, CF/F136, CF/F1E8, CF/F327) (= FX_MOVER_BASE_X - 11)
  BR_FX_MOVER_BASE_X          = 0xA368,   // [object] an effect object's move base X: FX_OBJ_X at the arm (C1/6AC5, C1/72E5, C1/7144); the steppers put the object at the base + the travelled offset (CF/F640, CF/F4DC, CF/F7C5)
  BR_MOVER_BASE_Y             = 0xA370,   // [combatant] a combatant's move base Y: FOOT_Y at the arm (C1/7085, C1/5144, C1/62D7, C1/6A01); the base of the steppers' Y (CF/F073, CF/F140, CF/F1DF, CF/F331) (= FX_MOVER_BASE_Y - 11)
  BR_FX_MOVER_BASE_Y          = 0xA37B,   // [object] an effect object's move base Y: FX_OBJ_Y at the arm (C1/6ACB, C1/72EB, C1/714C); the base of the steppers' Y (CF/F640, CF/F4EA, CF/F7D9)
  BR_MOVER_GOAL_X             = 0xA383,   // [combatant] a combatant's mover goal X (C1/70E0 from RESOLVED_POINT_X, C1/5285); the arrival tests CF/F263 and CF/F407 (= FX_MOVER_GOAL_X - 11)
  BR_FX_MOVER_GOAL_X          = 0xA38E,   // [object] an effect object's mover goal X (C1/71B7, C1/5386; the arrival test CF/F708)
  BR_MOVER_GOAL_Y             = 0xA396,   // [combatant] a combatant's mover goal Y (C1/70E6 from RESOLVED_POINT_Y, C1/528B); the arrival tests CF/F263 and CF/F407
  BR_FX_MOVER_GOAL_Y          = 0xA3A1,   // [object] an effect object's mover goal Y (C1/71B7, C1/5386)
  BR_PALCYCLE_LIVE            = 0xA3B9,   // [cycle 0..3] the script's palette cycle k runs: 1 by ops 61-64 (C1/5D93), 0 by ops 65-68 (C1/5DC1) and the action's wipe (CC/F0C4); the service CC/F1E7 skips an idle one (CC/F1ED)
  BR_PALCYCLE_STEP            = 0xA3BD,   // [cycle 0..3] palette cycle k's step: FF at the arm, INC per period (CC/F1FD), the record = the first $A3C9 + it, back to 0 past the last $A3CD (CC/F200-F211)
  BR_PALCYCLE_COUNT           = 0xA3C1,   // [cycle 0..3] palette cycle k's period countdown: 1 at the arm (C1/5D93), DEC a pass and reload from the period $A3C5 at 0 (CC/F1F2-F1FA)
  BR_PALCYCLE_PERIOD          = 0xA3C5,   // [cycle 0..3] palette cycle k's period, ops 61-64's operand 1 (C1/5D9D): the reload of PALCYCLE_COUNT (CC/F1F7-F1FA)
  BR_PALCYCLE_FIRST           = 0xA3C9,   // [cycle 0..3] palette cycle k's first record (ops 61-64's operand 2, C1/5D93); the period is at $A3C5 and the last record at $A3CD (CC/F200-F211)
  BR_PALCYCLE_LAST            = 0xA3CD,   // [cycle 0..3] palette cycle k's last record, ops 61-64's operand 3 (C1/5DA9): past it the step goes back to 0 and the record to PALCYCLE_FIRST (CC/F207-F211)
  BR_SHOWDAMAGE_STATE         = 0xA3D1,   // op 50's state: 0 idle, 1 digits cleared (C1/5AE0), 2 popups up (C1/5B2D), back to 0 at C1/5CE9; EndAction waits for 0 (C1/4D00)
  BR_POPUP_ANIM_STEP          = 0xA3D2,   // the popup animator's step: the index into the rise table D1/5E10 (D1/5E49), INC a frame (CF/E7AF), the 80 terminator ends it (CF/E78A); STZ by ShowDamage's second visit (C1/5B2D)
  BR_SHOWDAMAGE_SET           = 0xA3D3,   // op 50's low three bits, the ShowDamage record set its second visit shows: `$9895 & 07` (C1/5B33-5B38, its only writer; TAX into CC:F829); no reader in the battle banks
  BR_POPUP_ROW_ON             = 0xA3D4,   // [combatant] the combatant has a number row: 1 by ShowDamage's second visit (C1/5CBA), STZ by the action's teardown (CC/F08E); the compose's CF/EEA5 lays the row's four $922D entries while it is set (and SHOWDAMAGE_STATE)
  BR_FX_OBJ_ORDER             = 0xA3DF,   // [11 * object + combatant] the effect objects' draw-order matrix: 80 before / 40 after the combatant (ops 73 / 74 C1/6059, CF/F7FC; wiped CC/F0C4)
  BR_FX_OBJ_LINK              = 0xA437,   // [object] an effect object's link, FF none: a combatant, or 40 | object, whose point it takes every frame (CF/ECC2: CF/ECCB BMI skips); op 1C sets it (C1/56B0), op 1D (C1/56C1) and the wipes (CC/E35A, CC/F0D2) FF
  BR_CMD_HAND_REDRAW_REQ      = 0xA43F,   // the command hand's redraw request: counted by the keys (C1/125E, C1/1275, C1/12A2), drawn and cleared by the next head (C1/0872, STZ C1/08E4)
  BR_STATUS_POSE_CLASS        = 0xA440,   // the status scan C1/2F97's pose class for the combatant in hand (the matched record's +3, C1/3058; 12 low HP C1/3052): the PC pose tick adds 4 * it to its pointers (C1/2E6B); 2B while running away (C1/2E31-2E49)
  BR_STATUS_ICON_STATE        = 0xA441,   // [combatant] the status icon state: FF none, 80 low HP, else the matched record's state (C1/2F97, C1/3017, C1/303C)
  BR_STATUS_ICON_LATCH        = 0xA44C,   // [combatant] the icon state the dispatch last acted on; != STATUS_ICON_STATE runs the handler (C1/3093-309B); CF/F102 fills 55 to force it
  BR_STATUS_PALCYC_ON         = 0xA46D,   // [combatant] the MARK states' flag (states 6, 7, 11, 12, 13: C1/3185 INC; STZ C1/309E-30A7): no OBJ over the head, the seat's colours 1 and 12 cycle while it is set and OBJ_PALETTE_FLIPPED is not (CF/E7E0)
  BR_STATUS_ICON_STATE3       = 0xA478,   // [combatant] INC when the status icon's state 3 arms (C1/3104), STZ by every arm's clear (C1/30C4); never read
  BR_STATUS_ICON_ARMED        = 0xA48E,   // [combatant] the status-icon OBJ is armed / visible (C1/31B5 INC, C1/30B6 and C1/309E STZ; the builder CF/EE38 skips on 0)
  BR_STATUS_PALCYC_STEP       = 0xA499,   // [combatant] the MARK states' colour-cycle index: +2 a frame, wraps at 7C (CF/E7F1-E82E); cleared by the arm and the dispatch (C1/309E, C1/31B8)
  BR_DRAW_OFFSET_X            = 0xA4A4,   // [combatant] the script's signed X draw offset, added to $1D0C (CF/ED57); the orbit service's r*cos (CF/F21D), cleared C1/588D, CC/F091
  BR_DRAW_OFFSET_Y            = 0xA4AF,   // [combatant] the script's signed Y draw offset, added to $1D23 (CF/EAF8, CF/ED95): the slide's hop (CF/F158-F18B), ops C4/C5 (C1/6F9A), the orbit's r*sin (CF/F211)
  BR_STATUS_ICON_TIMER        = 0xA4BA,   // [combatant] the status icon's frame countdown: 1 at the arm (C1/31C5), DEC per build and reload from STATUS_ICON_PERIOD (CF/EE47-EE4C), stepping STATUS_ICON_FRAME
  BR_STATUS_ICON_PERIOD       = 0xA4C5,   // [combatant] the status icon's frame period: CC/F5FD[k] at the arm, the reload of STATUS_ICON_TIMER (CF/EE4C)
  BR_STATUS_ICON_GROUP        = 0xA4D0,   // [combatant] the status icon's record group, a byte offset set at the arm (C1/31B5..): the record = the icon table + it + 4 * STATUS_ICON_FRAME (CF/EE60)
  BR_STATUS_ICON_FRAME        = 0xA4DB,   // [combatant] the status icon's frame cursor: FF at the arm (C1/31BB), +1 per period and wraps at 4 (CF/EE52-EE5D); the record = ICON group + 4 * it (CF/EE60)
  BR_BOOT_POSE                = 0xA4DC,   // [combatant] the staging record's pose, published at the boot (C1/34A7)
  BR_ATTACKER_WEAPON          = 0xA4E7,   // the acting PC's equipped weapon id, $1C48[5 * seat] (C1/433D-4349, its only writer): x 15 the physical script's config (C1/434C), the index of the weapon sounds CD/6D4C / CD/6DAC (ops 7C / 7D, C1/61EB / C1/61F5)
  BR_ASC_POINT_BINDING        = 0xA4E8,   // [point 0..5] the bound points' bindings, 0 none: ops 81-84 / 47-48 store their point mode + 1 (C1/623C-6250); every frame C1/4212 resolves it - 1 into ASC_BOUND_POINT[2 * k] (C1/4218-4228); STZ per action (CC/F0B8)
  BR_TARGET_HAND_MOVED        = 0xA4EE,   // the target hand was placed or moved: counted at the opens and the navigation (C1/12B3, C1/1386, C1/14D2, C1/15FF, C1/160E), consumed by C1/1A53 (STZ C1/1A58)
  BR_BRACKET_PULSE_STEP       = 0xA4EF,   // the selection bracket's grey pulse step: +1 a frame, wraps at 62 (CF/E5AA-E5B0), the colour = D1:5980[2 * it]; FF at the boot
  BR_VICTORY_MARK             = 0xA5A9,   // FF when the scan finds no enemy left, the victory (C1/817E-8183 `LDA #FF / STA $A5A9`, its only writer; no reader in the battle banks)
  BR_HEADING                  = 0xA5AA,   // [combatant] a combatant's move heading (angle): op 76's bearing (C1/6144), op 85 (C1/6258); ops A8/A9 read it (C1/69F1, C1/6B1E)
  BR_FX_OBJ_MOVE_HEADING      = 0xA5B5,   // [slot] an effect object's move heading (angle): op 76 (C1/6144 role >= 8), op 85 (C1/628C); op A8 copies it to $A355 (C1/6A99)
  BR_ENEMY_REC4_BIT7          = 0xA5C5,   // [slot] 80 when the enemy record's +4 has bit 7: the loader's `STA $A5C5,Y` beside FRONT_ENTRY's (CC/EB75-EB83); written only, nothing reads it
  BR_FRONT_ENTRY              = 0xA5CD,   // [combatant] bit 0: the script's always-in-front draw entry (ops 27 / 28, C1/5806 / C1/5840; the draw list CF/E855); bit 7: the enemy record's +4 bit 7 from the loader (CC/EB80 `STA $A5D0,Y`), a body the box test skips (C1/28C2)
  BR_OBJ_PRIORITY_BASE        = 0xA5E3,   // the fight's OBJ attribute base: (BATTLE_FLAGS & 10) | 20, the OAM priority bits (CF/FBAE-FBB5); ORed into the shadow (CF/EA8A), icon (CF/EE88) and effect cells
  BR_SHADOW_ON                = 0xA5D8,   // [combatant] the ground shadow is drawn: script op D0 INC (C1/7013, C1/7020), D1 STZ (C1/7042, C1/704F); the compose's CF/EA8A `LDA $A5CC,X` (X = combatant + 0C). The port keeps it in CtBattleHost.ascShadow
  BR_ENEMY_MOVE_REF_X         = 0xA5E4,   // [slot] the mover's reference point X: the target's X + radius * trig(bearing + 40) (C1/3A9B, C1/3C16-3C25); C1/3B24 / C1/3CA7 hand it to the position machine as POS_MIRROR_X entry 0B
  BR_ENEMY_MOVE_REF_Y         = 0xA5EC,   // [slot] the mover's reference point Y: the target's Y + radius * trig(bearing) (C1/3A89, C1/3C09-3C13); C1/3B24 / C1/3CA7 hand it to the position machine as POS_MIRROR_Y entry 0B
  BR_MOVE_WANDER_ORBIT_DIR    = 0xA5F4,   // [slot] move class 5's orbit direction: 0 -> +10, else F0 on the bearing (C1/3D67); EOR #01 when the step is blocked (C1/3E1D)
  BR_MOVE_WANDER_RADIUS       = 0xA5FC,   // move class 5's reference radius: 20, doubled for mode 0E (C1/3BF2-3C01 ASL), -> $AE; the orbit arm reads it (C1/3D79, C1/3DB2)
  BR_MOVE_ORBIT_CAPTURED      = 0xA5FD,   // [slot] move class 6's init-once latch: 0 -> the orbit's centre/angle are captured and it is INCed (C1/3E41-3E46); the other classes clear it (C1/3779, C1/379C, C1/38C1, C1/395B, C1/3A3F, C1/3BC4)
  BR_MOVE_ORBIT_CENTRE_X      = 0xA605,   // [slot] move class 6's orbit centre X: the enemy's own X at the capture (C1/3E52-3E55); the reference X = it + (MOVE_ORBIT_RADIUS + 20) * trig(angle + 40) (C1/3E95-3EAB)
  BR_MOVE_ORBIT_CENTRE_Y      = 0xA60D,   // [slot] move class 6's orbit centre Y: the enemy's own Y + 10 at the capture (C1/3E49-3E4F); the reference Y = it + MOVE_ORBIT_RADIUS * trig(angle) (C1/3E83-3E93)
  BR_MOVE_ORBIT_ANGLE         = 0xA615,   // [slot] move class 6's orbit angle: C0 at the capture (C1/3E58), +-10 a pass (C1/3E6B), +-the kick at a reversal (C1/3F30, C1/3F38)
  BR_MOVE_ORBIT_DIR           = 0xA61D,   // [slot] move class 6's orbit direction: 0 at the capture (C1/3E5D), picks +10 / F0 (C1/3E60), EOR #01 at a reversal (C1/3F41)
  BR_MOVE_ORBIT_RADIUS        = 0xA625,   // move class 6's orbit radius: 20, halved for mode 0A (C1/3E74-3E80 LSR) -> $AE for Y; + 20 for X (C1/3E95-3E9B)
  BR_TARGET_HIGHLIGHT         = 0xA62D,   // [0..10] the highlighted / chosen targets (C1/2085)
  BR_FX_MOVER_STEPS           = 0xA644,   // [object] an effect object's forward steps left (ops A8 / A9 C1/6AA1, C1/68AC): the stepper's `DEC $A644,X / BEQ done` (CF/F640)
  BR_FX_FRAME_BUILD_INDEX     = 0xA650,   // the effect frame builder's frame index (word): 0 at C1/4893, INC per frame built (C1/49E8); CC:F7C0[2 * it] is the frame's place in $4500 and $A05B[it] its cell count (C1/4943)
  BR_FX_FRAME_STREAM_POS      = 0xA652,   // the effect frame builder's read offset (word) into the decompressed frame stream at $2D00: 0 at C1/4893, advanced by C1/4943 (headers, row masks, two bytes a cell C1/49C6)
  BR_READY_QUEUE              = 0xA6D9,   // [0..2] the PCs' ready queue: a seat or FF
  BR_READY_QUEUE_HEAD         = 0xA6DD,   // the ready queue's head cursor
  BR_READY_QUEUE_COUNT        = 0xA6DE,   // the PCs in the ready queue: INC at the enqueue (C1/1BA0), DEC at the confirm / dequeue (C1/1721, C1/1BD6); C1/056A's $95F1 = it - 1
  BR_READY_HEAD_DRAWN         = 0xA6DF,   // the head cursor the command strip was last rebuilt for: != READY_QUEUE_HEAD rebuilds and copies it (C1/0C4E-0C56); FE / FF are the forced-rebuild marks (C1/1C0B, C1/1719, C1/1397)
  BR_HUD_SEAT_ROTATION        = 0xA6E0,   // the strip refresh's rotating seat: (it + 1) mod 3 a pass (C1/05BC-05C9), the seat whose HP / MP / ATB that pass redraws; FF at the boot (CC/E30B..)
  BR_TECH_LIST_TEXT_POSTED    = 0xA6E1,   // [i] the Tech list's text image, 0x180 bytes = BG3 rows 1..6 x 32 cells (tile, attribute): 2900 at the boot (CC/E4CB), the tiles of $99E3 copied in (C1/0C86-0C96); posted to VRAM $7820 from $7E:A6E1 (CF/FD47)
  BR_TECH_LIST_BUILDING       = 0xA862,   // non-zero while the open Tech list is built: INC C1/12CE, C1/0A88 and C1/0AD3, STZ C1/12D7; the command pass leaves its pad tests while it is set (C1/118A BNE ->11DB); STZ at the confirm and the removal (C1/1745, C1/1C36)
  BR_TECH_CURSOR_MEMORY       = 0xA863,   // [seat] the tech list's remembered cursor row ($95DF,X): saved at the confirm (C1/164A, gated LIST_CURSOR_MEMORY), restored at the enqueue (C1/1B70) and the cancel (C1/138F)
  BR_TECH_SCROLL_MEMORY       = 0xA866,   // [seat] the tech list's remembered scroll base ($95EB,X): saved at the confirm (C1/1644), restored at the enqueue (C1/1B76) and the cancel (C1/138F)
  BR_TECH_STRIP_REDRAW_REQ    = 0xA86A,   // the Tech list's strip must be laid again: INC at the list's open and at the return from a PC-side target select (C1/15AE-15B1); the next head copies D1:5A50 into $0B40, INCs STRIP_UPLOAD_REQ and clears it (C1/0E9D-0EB4)
  BR_MENU_SUBMODE_STASH       = 0xA86B,   // MENU_SUBMODE + 1 stashed while a PC-side target select covers the submenu, 0 none: the cancel / confirm give it back (C1/1580-158C, C1/161A-1623), STZ C1/1BF6
  BR_MOVER_MODE               = 0xA86D,   // [combatant] a combatant's script mover mode, the index of CF/F01E's dispatch: 0 ops 11/12 (C1/51C7), 2 the walk, 3/5 the orbit (C1/6D8x, $8F), 4 (C1/70EC), 7 (C1/5271)
  BR_FX_OBJ_MOVER_MODE        = 0xA878,   // [slot] an effect object's mover mode, the index of CF/F02E's dispatch (CF/EFF2): 3/5 the orbit (C1/6EE4, $8F), 4 (C1/71C3), 0 (C1/72D3), 7 (C1/5372), 2 (C1/6AB5)
  BR_MOVE_LAW_X               = 0xA880,   // the movement laws' X result (word): the linear law's unit step (C1/65BA: C1/661F, C1/6641, the sign C1/664A), the hop law's 4 * dx (C1/6671); the arms multiply it by the speed (C1/508C, C1/6331) and store it as the mover's step
  BR_MOVE_LAW_Y               = 0xA882,   // the movement laws' Y result (word), MOVE_LAW_X's pair (C1/6619, C1/6647; C1/50A3, C1/6348)
  BR_MOVER_STEP_X             = 0xA888,   // [2 * combatant] a combatant slide's X step a tick (word, 8.8): C1/51D2; read CF/F04E, CF/F28B
  BR_FX_MOVER_STEP_X          = 0xA89E,   // [2 * object] an effect object slide's X step a tick (word, 8.8): C1/50FC, C1/64F6, C1/72F6; read CF/F4C2, CF/F729
  BR_MOVER_STEP_Y             = 0xA8AE,   // [2 * combatant] a combatant slide's Y step a tick (word, 8.8): C1/51DB; read CF/F058, CF/F295
  BR_FX_MOVER_STEP_Y          = 0xA8C4,   // [2 * object] an effect object slide's Y step a tick (word, 8.8): C1/5102, C1/64FC, C1/72FC; read CF/F4CC, CF/F733
  BR_MOVER_SLIDE_X            = 0xA8D4,   // [2 * combatant] a combatant slide's X offset (word, 8.8): 0 at the arm (C1/51DF, C1/7121), += the step $A888 a tick (CF/F051, CF/F28B); the foot X = MOVER_BASE_X + its high byte (CF/F068, CF/F136, CF/F327)
  BR_FX_MOVER_SLIDE_X         = 0xA8EA,   // [2 * object] an effect object slide's X offset (word, 8.8): 0 at the arm (C1/5106, C1/71F8), += the step $A89E a tick (CF/F4C2, CF/F72C); FX_OBJ_X = FX_MOVER_BASE_X + its high byte (CF/F4DC, CF/F7C5)
  BR_MOVER_SLIDE_Y            = 0xA8FA,   // [2 * combatant] a combatant slide's Y offset (word, 8.8): 0 at the arm (C1/51E2, C1/7124), += the step $A8AE a tick (CF/F05B, CF/F295); the foot Y = MOVER_BASE_Y + its high byte (CF/F073, CF/F140, CF/F331)
  BR_FX_MOVER_SLIDE_Y         = 0xA910,   // [2 * object] an effect object slide's Y offset (word, 8.8): 0 at the arm (C1/5109, C1/71FB), += the step $A8C4 a tick (CF/F4CC, CF/F736); FX_OBJ_Y = FX_MOVER_BASE_Y + its high byte, less the hop's height (CF/F4EA, CF/F7D9)
  BR_HOP_VELOCITY             = 0xA920,   // [4 * combatant] the hop's vertical speed for a combatant (32 bits, a word at the arm: C1/63BF, 7FFF C1/7117): HOP_DECEL off it rising (CF/F0C7), back on falling (CF/F0E0); HOP_HEIGHT takes it
  BR_FX_HOP_VELOCITY          = 0xA94C,   // [4 * object] the hop's vertical speed for an effect object (32 bits; C1/6506, 7FFF C1/71EE): FX_HOP_DECEL off it rising (CF/F543), back on falling (CF/F55C); FX_HOP_HEIGHT takes it
  BR_HOP_HEIGHT               = 0xA96C,   // [4 * combatant] the hop-slide's height for a combatant (32 bits): 0 at the arm (C1/63CF, C1/7127), += the velocity $A920 rising, -= falling (CF/F0FE-F122, CF/F2EA-F314); its third byte is the height DRAW_OFFSET_Y takes (CF/F31B)
  BR_FX_HOP_HEIGHT            = 0xA998,   // [4 * object] the hop-slide's height for an effect object (32 bits): 0 at the arm (C1/6516, C1/71FE), += the velocity $A94C rising, -= falling (CF/F57A-F59E, CF/F788-F7B2); its third byte comes off FX_OBJ_Y (CF/F7B9)
  BR_HOP_DECEL                = 0xA9B8,   // [2 * combatant] what a sub-step of the hop takes off HOP_VELOCITY rising and gives back falling (word): C1/63BA, 00FF C1/7112
  BR_FX_HOP_DECEL             = 0xA9CE,   // [2 * object] what a sub-step of the hop takes off FX_HOP_VELOCITY rising and gives back falling (word): C1/6501, 00FF C1/71E9
  BR_HOP_PHASE                = 0xA9DE,   // [2 * combatant] the hop-slide's phase for a combatant (mover mode 4): 0 rising, 1 falling (CF/F2AC, the height's sign CF/F2EA); the goal is tested once it falls (CF/F23D); 0 at the arm (C1/7209)
  BR_FX_HOP_PHASE             = 0xA9F4,   // [2 * object] the hop-slide's phase for an effect object (mode 4, CF/F6E2): 0 the velocity $A94C falls to 0 (rising), 1 it grows back (falling, CF/F74A-F7B2); the goal is tested once it falls (CF/F6E4)
  BR_HOP_HEIGHT_ONCE          = 0xAA04,   // [2 * combatant] the hop's height-once flag (word): ops 98 / 9A's mm byte (C1/6365 from $90), 0 at the hop-slide's arm (C1/70CC); set -> DRAW_OFFSET_Y = -height, clear -> twice it (CF/F14E, CF/F33B-F350)
  BR_FX_HOP_HEIGHT_ONCE       = 0xAA1A,   // [2 * object] an effect object's height-once flag (word): the mm byte (C1/64A8 from $90), 0 at the hop-slide's arm (C1/7195); set -> the height comes off FX_OBJ_Y once, clear -> twice (CF/F5C4, CF/F7D3)
  BR_HOP_VELOCITY_RESET       = 0xAA3D,   // [2 * combatant] the speed HOP_VELOCITY starts again from when the fall carries past a word (CF/F0EB, CF/F2DD): the arm's own (C1/63C2, C1/711A)
  BR_FX_HOP_VELOCITY_RESET    = 0xAA53,   // [2 * object] the speed FX_HOP_VELOCITY starts again from when the fall carries past a word (CF/F567, CF/F77B): the arm's own (C1/6509, C1/71F1)
  BR_PART_LINK_COUNT          = 0xAA63,   // the enemy slots staged with record +4 bit 3 (CC/EB86 INC; the master's slot in $A002): non-zero runs the parts' link CF/F9D3 every frame (CF/E75C) and the boot's offsets from the master (CC/EC31)
  BR_PART_LINK_DX             = 0xAA64,   // [slot] a linked part's X offset from the master LINK_MASTER_SLOT: its foot X - the master's at the boot (CC/EC31-EC51); the link puts it at the master's X + it every frame (CF/F9E3)
  BR_PART_LINK_DY             = 0xAA6C,   // [slot] a linked part's Y offset from the master LINK_MASTER_SLOT: its foot Y - the master's at the boot (CC/EC5A); the link puts it at the master's Y + it every frame (CF/F9ED)
  BR_ORBIT_CENTRE_X           = 0xAA74,   // [combatant] a combatant's orbit centre X: RESOLVED_POINT_X at the arm, stored with the foot (C1/6D40, C1/6DEC); written only -- the motion lives in the draw offsets (= FX_ORBIT_CENTRE_X - 11)
  BR_FX_ORBIT_CENTRE_X        = 0xAA7F,   // [object] an effect object's orbit centre X (ops C0 / C2: RESOLVED_POINT_X, C1/6EA5); FX_OBJ_X = it + r*cos (CF/F6B6)
  BR_ORBIT_CENTRE_Y           = 0xAA87,   // [combatant] a combatant's orbit centre Y: RESOLVED_POINT_Y at the arm, stored with the foot (C1/6D49, C1/6DF5); written only (= FX_ORBIT_CENTRE_Y - 11)
  BR_FX_ORBIT_CENTRE_Y        = 0xAA92,   // [object] an effect object's orbit centre Y (RESOLVED_POINT_Y, C1/6EAB); FX_OBJ_Y = it + r*sin (CF/F6BF)
  BR_ORBIT_ANGLE              = 0xAA9A,   // [combatant] a combatant's orbit angle (ops C1/C2): armed one step before the start (C1/6D5C-6D7F), += $AAD3 a visit; DRAW_OFFSET_Y/X = r*sin / r*cos of it (CF/F211, CF/F21D)
  BR_FX_OBJ_ORBIT_ANGLE       = 0xAAA5,   // [slot] an effect object's orbit angle (ops C0/C2): armed one step before the start (C1/6EB5-6ED5), += $AADE a visit (CF/F699); < 80 picks the depth in mode 5 (CF/F7FC)
  BR_ORBIT_COUNT              = 0xAAAD,   // [2 * combatant] a combatant's orbit visits left (word): ($40 * c) / speed at the arm (C1/6DA8, C1/6E54), -1 a visit and MOVER_DONE at 0 (CF/F223, CF/F385)
  BR_FX_ORBIT_COUNT           = 0xAAC3,   // [2 * object] an effect object's orbit visits left (word): ($40 * c) / speed at the arm (C1/6F05-6F0F), -1 a visit and FX_MOVER_DONE at 0 (CF/F6C7-F6D5)
  BR_ORBIT_ANGLE_STEP         = 0xAAD3,   // [combatant] a combatant's orbit angle step: + MOVER_SPEED or its negative by the op's bit 7 (C1/6D5C-6D7F); ORBIT_ANGLE += it a visit
  BR_FX_ORBIT_ANGLE_STEP      = 0xAADE,   // [object] an effect object's orbit angle step: + FX_MOVER_SPEED or its negative (C1/6EB5-6ED5); FX_OBJ_ORBIT_ANGLE += it a visit (CF/F699)
  BR_ORBIT_RADIUS             = 0xAAE6,   // [combatant] a combatant's orbit radius: the op's a & 7F at the arm (ops C1 / C2, C1/6D7A-6D82; C1/6E26); the visit's r, halved for the Y term in mode 5 (CF/F1FF, CF/F35B / F371)
  BR_FX_ORBIT_RADIUS          = 0xAAF1,   // [object] an effect object's orbit radius: the op's a & 7F (C1/6ED8-6EDC); the visit's r (CF/F694)
  BR_HOP_MIDPOINT_X           = 0xAAF9,   // the hop law's midpoint X: the position -/+ |dx| / 2 (C1/6671, C1/66D5-66EA); op D3 resolves to it (C1/720E)
  BR_HOP_MIDPOINT_Y           = 0xAAFA,   // the hop law's midpoint Y: the position -/+ |dy| / 2, raised by 40 and floored at 0 (C1/6700-6722); op D3 resolves to it (C1/720E)
  BR_ASC_D4_TIMER             = 0xAAFC,   // op D4's wait timer (word): 0024 at the hop law (C1/6725-672A); D3's C1/7313 leaves it $AAFC - $AAFE or 0 (C1/7326-7345); D4 counts it down to 0 before it waits for the move (C1/7349-7357); STZ at the action's wipe (CC/F0F5)
  BR_ASC_D5_TIMER             = 0xAAFE,   // the hop law's second timer (word), ASC_D4_TIMER's pair: C1/65BA leaves the dominant distance in it (C1/6602 / C1/662A), D3's C1/7313 divides that by the speed (C1/7315-7321 STX) and keeps $AAFE - $AAFC or 0 (C1/7326-7345); C1/73AD counts it down to 0 (LDA $AAFE / ORA $AAFF, SBC #01)
  BR_MOVER_ARRIVAL_LATCH      = 0xAB00,   // [combatant] mover mode 4's arrival latch: 0 at the arm (C1/70EC-70FA); raised once the combatant is within 10 px of its goal and landed (CF/F26A-F277), after which the test is 1 px (CF/F278)
  BR_FX_MOVER_ARRIVAL_LATCH   = 0xAB0B,   // [object] an effect object's mode 4 arrival latch: 0 at the arm (C1/71C3-71D1); raised within 18 px of the goal (CF/F712), after which the test is 1 px (CF/F716)
  BR_SHAKE_TICKS_LEFT         = 0xAB13,   // [combatant] the script shake's (op D8, mover mode 6) ticks left: the op's zz + 1 at the arm (C1/74E6, C1/7517); CF/F3BC DEC a tick, at 0 the draw offsets and MOVER_LIVE clear
  BR_SHAKE_RADIUS             = 0xAB1E,   // [combatant] the script shake's radius: op D8's xx (C1/74DC, C1/750D); the displaced phase's draw offsets are it along HEADING (CF/F3D7)
  BR_SHAKE_FLIP_COUNT         = 0xAB29,   // [combatant] the script shake's (op D8, mover mode 6) flip countdown: 1 at the arm (C1/74B4), DEC a tick, at 0 reloads from $AB34 and flips SHAKE_AT_REST (CF/F3BA)
  BR_SHAKE_FLIP_PERIOD        = 0xAB34,   // [combatant] the script shake's flip period: op D8's yy (C1/74E1, C1/7512); SHAKE_FLIP_COUNT reloads from it at 0 (CF/F3D1)
  BR_SHAKE_AT_REST            = 0xAB3F,   // [combatant] the script shake's phase, EOR #01 per flip (CF/F3BA): 1 the draw offsets are 0 (rest), 0 they are the radius $AB1E along HEADING; 1 at the arm (C1/74B4)
  BR_PAL_ROTATE_COUNT         = 0xAB4A,   // the OBJ palette rotation's countdown (op 6B, C1/5EDF: 1): CF/E602 DECs it while $AB4E, at 0 reloads the period $AB4B and rotates OBJ palette 4's colours 1-12
  BR_PAL_ROTATE_PERIOD        = 0xAB4B,   // the OBJ palette 4 rotation's period in frames: op 6B's xx (C1/5EE2); PAL_ROTATE_COUNT reloads from it at 0 (CF/E612)
  BR_PAL_ROTATE_ON            = 0xAB4E,   // the OBJ palette 4 rotation is on: op 6B sets it with the period $AB4B and the count $AB4A (C1/5EDF-5EEA); CF/E602 rotates while set; op 6D (C1/5F9A) and the action's end (C1/40EF) STZ
  BR_FX_OBJ_ORDER_COMBATANT   = 0xAB4F,   // [object] the combatant an effect object's OAM order was set against: ops 73 / 74 store role rr's combatant (C1/606C-6074) with FX_OBJ_ORDER[object * 11 + it]; mover mode 5 rewrites that entry by the orbit angle (CF/F7FC, CF/F812)
  BR_FX_OBJ_PRIORITY_DEFAULT  = 0xAB57,   // [object] an effect object's default OAM priority bits: OBJ_PRIORITY_BASE at the boot (CC/E408-E412); op DA puts it back into FX_OBJ_PRIORITY (C1/7579, C1/75B0)
  BR_FX_OBJ_PRIORITY          = 0xAB5F,   // [object] an effect object's OAM priority bits: its cells' attribute is (cell & CF) | it (CF/EF66); OBJ_PRIORITY_BASE at the boot (CC/E408-E412), script ops D9 / DA (C1/753A)
  BR_TRAIL_SHIFT_PERIOD       = 0xAB67,   // [combatant] the afterimage's record period: op A4's rr (C1/6940, C1/697F); TRAIL_SHIFT_COUNT reloads from it at 0 (CF/ED2D)
  BR_TRAIL_SHIFT_COUNT        = 0xAB72,   // [combatant] the afterimage's history countdown: CF/ED25 DEC, at 0 reloads from the period $AB67 and shifts the four history points back one; 1 at the arm (ops A4 / A5, C1/6948)
  BR_TRAIL_DRAW_PERIOD        = 0xAB7D,   // [combatant] the afterimage's draw period: op A4's dd (C1/6945, C1/6984); TRAIL_DRAW_COUNT reloads from it at 0 (CF/E933, $AB71,X with X = combatant + 0C)
  BR_TRAIL_DRAW_COUNT         = 0xAB88,   // [combatant] the afterimage's draw countdown: CF/E92E DEC ($AB7C,X with X = combatant + 0C), at 0 reloads from the draw period $AB7D and the four copies are drawn; 1 at the arm (C1/694D)
  BR_TRAIL_X                  = 0xAB93,   // [22 * point + combatant] the afterimage's four history X (low bytes), point 0 the newest = FOOT_X + DRAW_OFFSET_X (CF/ED57), shifted $AB93 -> $ABA9 -> $ABBF -> $ABD5 (CF/ED33-ED42); all = FOOT_X at the arm (C1/6950)
  BR_TRAIL_Y                  = 0xAB9E,   // [22 * point + combatant] the afterimage's four history Y (low bytes), point 0 the newest = FOOT_Y + DRAW_OFFSET_Y (CF/ED95), shifted $AB9E -> $ABB4 -> $ABCA -> $ABE0 (CF/ED71-ED80); all = FOOT_Y at the arm (C1/695F)
  BR_MOVER_STEPS_LEFT         = 0xABEB,   // [combatant] a combatant's straight-slide steps left: dominant distance / MOVER_SPEED (C1/5151-51A3); DEC CF/F07C, at 0 the slide is done
  BR_FX_MOVER_STEPS_LEFT      = 0xABF6,   // [object] an effect object's straight-slide steps left: dominant distance / FX_MOVER_SPEED (C1/7281, C1/5089); mover mode 0 steps while non-zero and its DEC to 0 sets FX_MOVER_DONE (CF/F4B9, CF/F4F8)
  BR_HOMING_HEADING           = 0xAC11,   // [combatant] op 15's (mover mode 7) heading: the op's hh, or HEADING when FF, at the arm (C1/5266, C1/52D8); turned toward the bearing up to MOVER_SPEED units a tick and stored back (CF/F44B-F47B); the step's angle (CF/F488, CF/F493)
  BR_FX_HOMING_HEADING        = 0xAC1C,   // [object] an effect object's op 15 (mode 7) heading: the start heading at the arm (C1/5367); turned toward the bearing and stored back (CF/F8DC-F90C); the step's angle (CF/F91D, CF/F92E)
  BR_HOMING_LOCKED            = 0xAC24,   // [combatant] op 15's lock: 0 at the arm (C1/5282, C1/52F4); INC when a turn unit lands on the bearing (CF/F478), after which the heading is the bearing itself (CF/F441)
  BR_FX_HOMING_LOCKED         = 0xAC2F,   // [object] an effect object's op 15 lock: 0 at the arm (C1/5383); INC when a turn unit lands on the bearing (CF/F909), after which the heading is the bearing (CF/F8D2)
  BR_HOMING_TURN_DIR          = 0xAC37,   // [combatant] op 15's turn direction from C1/53B0 (C1/526E, C1/52E0): 0 the heading steps +1 a unit, 1 it steps -1 (CF/F453)
  BR_FX_HOMING_TURN_DIR       = 0xAC42,   // [object] an effect object's op 15 turn direction from C1/53B0 (C1/536F): 0 the heading steps +1 a unit, 1 it steps -1 (CF/F8E4)
  BR_POPUP_ANIM_RUNNING       = 0xAC5A,   // the popup animator is running: set by ShowDamage's second visit (C1/5CD7), cleared at D1/5E10's terminator (CF/E7D3); CF/E781 walks while set, ShowDamage waits on it (C1/5CE0)
  BR_CLOSE_VICTIMS            = 0xAC5C,   // [0..] the action's victims again, FF-closed: the primary then OTHER_TARGETS_MASK's bits, written with ACTION_ROLES + 3 (CC/F19B-F1C7); the close walks it for a PC victim (C1/4136-4146)
  BR_TRAIL_X_HI               = 0xAC64,   // [22 * point + combatant] the afterimage's four history X, high bytes (TRAIL_X's): the newest = the sign of DRAW_OFFSET_X plus the add's carry (CF/ED57-ED6E), shifted $AC64 -> $AC7A -> $AC90 -> $ACA6 (CF/ED45-ED54)
  BR_TRAIL_Y_HI               = 0xAC6F,   // [22 * point + combatant] the afterimage's four history Y, high bytes (TRAIL_Y's): the newest = the sign of DRAW_OFFSET_Y plus the add's carry (CF/ED95-EDAC), shifted $AC6F -> $AC85 -> $AC9B -> $ACB1 (CF/ED83-ED92)
  BR_ENEMY_NAMES              = 0xACBC,   // [24 * kind] the names of the fight's three kinds of enemy, two rows of 11 tiles and an end each (CC/ED50-ED75 from the name buffer; C1/04FE, C1/0521)
  BR_STAGE_AMOUNT             = 0xAD89,   // the amount (word) the formulas hand to the stager C1/EBF8: damage / heal / MP (C1/DCB1, C1/DAAC, C1/D478; negated for a heal with $B202 = 80)
  BR_RESOLVED_TARGET_COUNT    = 0xAD8D,   // the entries in RESOLVED_TARGETS
  BR_RESOLVED_TARGETS         = 0xAD8E,   // [0..10] the target resolver's list (C1/C1DD)
  BR_EMPTY_SEAT_COUNT         = 0xAD9A,   // extra effect 4's count of the PC seats 0-2 whose ROSTER_ID is FF (C1/EDFF STA 0, C1/EE09 INC); the damage is x (it + 1) (C1/EE12-EE1E)
  BR_POPUP_SET                = 0xAD9B,   // the ShowDamage record set being written (0..3, 0x2C bytes each): C1/E89F's index = combatant * 4 + it * 2C; INC per effect (C1/D707, C1/D46B), 0 at FD/ACEE and the formula heads
  BR_POPUP_REC_VALUE          = 0xAD9C,   // [4 * combatant + 0x2C * set] a ShowDamage record's value (word), POPUP_REC_KIND's record -2: STAGE_AMOUNT at the stager (C1/D417-D423, C1/B33E), 0 on a miss (C1/E909); FD/ACEE clears; read by C1/5B70, C1/41BE
  BR_POPUP_REC_KIND           = 0xAD9E,   // [4 * combatant + 0x2C * set] a ShowDamage record's kind byte (the record's value word is at -2, $AD9C): 1 HP restore (C1/DAC9), 2 MP restore (C1/DB54), 3 damage (C1/DE6A), 5 miss (C1/E904); read by C1/5B70
  BR_ATTACKER_HDR_FLAGS       = 0xAE4D,   // the attacker's staged header byte +7
  BR_ATTACKER_HDR_BYTE8       = 0xAE4E,   // the attacker's staged header byte +8: bit 7 the weapon's extra effect (C1/EA7D), bits 0-1 defence x n/4 (C1/E741); mirrored with ATTACKER_HDR_FLAGS by C1/EB0E
  BR_ENEMY_ACTION_REC_BYTE2   = 0xAE55,   // the enemy action record's byte +2 (C1/D874-D878); bit 3 clear lets an action on an enemy arm the counter (C1/8E97 BIT #08 -> COUNTER_ARMED = 1), then STZ (C1/8EA3)
  BR_EXTRA_EFFECT_SEL_HIT_SAVED = 0xAE57,   // EXTRA_EFFECT_SEL kept across one hit of a multi-hit effect: saved before C1/D2DE (C1/D45C-D45F), put back after it (C1/D465-D468)
  BR_TARGET_MASKS_BEFORE_DROP = 0xAE58,   // PRIMARY_TARGET_MASK | OTHER_TARGETS_MASK before the target's bit is taken out of both (word; C1/F15C-F162); never read
  BR_TECH_CHECK_BLOCK_MP      = 0xAE5B,   // the tech check's word for a participant: the block offset, seat * $80 (C1/D777 STX), then that block's MP (C1/D791-D797), compared with the tech's cost (C1/D79D)
  BR_ENEMY_LOOT_FLAGS         = 0xAE5D,   // [slot] the enemy's reward flags from CC/5E00[id * 7] at the boot (C1/FD60-FD9A): bit 7 a charm item (+5 != 0), bit 6 a drop (+4 != 0); the drop roll FD/AC16 wants bit 6
  BR_DYING_MARK_HELD_BY_COMBATANT = 0xAE62,   // [combatant] the enemies' DYING_MARK bytes set aside around the early death scan, indexed by combatant (= $AE65 - 3, enemies only): C1/B762-B76A moves $AEB3,slot to $AE65,slot, C1/B7BC `STZ $AE62,X` drops the entry of the enemy it marks now, C1/B7DF puts the rest back after the scan
  BR_SEAT_FORWARD             = 0xAE6D,   // [combatant] the forwarding table: who took this combatant's place; the identity at the boot (FD/B223), swapped by the enemy swap (C1/9C06-9C17), read by the target redirect C1/C8F7 (C1/C903)
  BR_EXTRA_EFFECT_SEL_WEAPON_SAVED = 0xAE78,   // EXTRA_EFFECT_SEL kept across the weapon's own extra effect: saved at C1/EA6F-EA72, the attacker's +$46 replaces it for its pass (C1/EA89), put back at C1/EA95-EA98
  BR_CHAOS_SEEN               = 0xAE7A,   // [combatant] the chaos bit (status +1E bit 2) as the last rebuild saw it (C1/B1F3-B213): a change makes the enemy's AI choose again
  BR_MULTI_HIT_SUM            = 0xAE7B,   // the action's running damage sum (word): += each hit's damage (C1/DE79-DE7D), 0 at the formula's prelude (C1/D527, C1/D7C8); kind 8 stages it (C1/D478)
  BR_DEATH_LATCHED            = 0xAE82,   // [combatant] the combatant's death is on record: 1 with DYING_MARK (C1/B7AF-B7B6, C1/EC6E-EC71) and per dying enemy at the scan's head (C1/AC6C); the fallen sweeps skip it (C1/B78B, C1/B3A3); the slots' ($AE85) are the field's killed mask $7F01EE (FD/AAB0)
  BR_ACTION_HDR_BYTE0         = 0xAE90,   // the action header's first byte (ACTION_ACTOR, ACTION_KIND, ACTION_ID, ACTION_HDR_FLAGS follow at $AE91-$AE94): 00 from every writer (C1/ACF3 the enemy's command, C1/BACA the item, C1/BB94 the tech, C1/BFD1 the status actions)
  BR_ACTION_ACTOR             = 0xAE91,   // the action header's actor, a combatant (C1/ACF2 from CURRENT_ACTOR; C1/BBA1, C1/C671; 0 on the status actions C1/895B); CC/F156 makes it role 0 ($A014)
  BR_ACTION_KIND              = 0xAE92,   // the action's kind: 1 physical, 2 tech, 3 item
  BR_ACTION_ID                = 0xAE93,   // the action's tech / item id
  BR_ACTION_HDR_FLAGS         = 0xAE94,   // the action header's flag byte: bit 6 makes the script loader take the header's word 2 ($A0B3 = it & 40, C1/4093) -- set by a miss (C1/E91D) and an emptied mask (C1/F1B8); nonzero skips the third staging upload (C1/4844)
  BR_PRIMARY_TARGET_MASK      = 0xAE95,   // the first victim's bit (word, bit 15 = combatant 0): 0x8000 >> TARGET_LIST[0] (C1/AD09); the animation's role 3 $A017 is its first set bit (CC/F186)
  BR_COACTOR_SEAT             = 0xAE97,   // [0..1] the action's co-actors (a double / triple tech's participants 1 and 2), FF none: C1/8D1F, C1/BFC8 FF, C1/C762-C77F from $B1BE; CC/F156 makes them roles 1/2 ($A015/$A016)
  BR_OTHER_TARGETS_MASK       = 0xAE99,   // the other victims' bits (word, bit 15 = combatant 0): OR of 0x8000 >> TARGET_LIST[k], k >= 1 (C1/AD35); the animation's list $A018.. is its set bits (CC/F1AD); track 4 runs only with it (C1/4BBE)
  BR_ACTION_CRIT              = 0xAE9B,   // bit 7: the hit was a critical -- set after the crit roll (C1/EDB0 ORA #80); picks the crit animation variant (C1/435B), extra effect 13 doubles on it (C1/F1C7); STZ with the header's masks (C1/8D1C, C1/BFC5)
  BR_DYING_MARK               = 0xAEB0,   // [combatant] the death byte ($AEB3 + slot for an enemy): 1 = marked dying, the post-action scan takes it (C1/DDF7, C1/B3AF, C1/B7AF; CF/FE20 STZ CF/FE30)
  BR_DEATH_SCAN_REQ           = 0xAEB2,   // a death is marked: the post-action death scan C1/AC5E runs only while set (LDA $AEB2 / BEQ); set with DYING_MARK (C1/DDF7, C1/B3B4), STZ C1/B7DC; C1/D6F0 clears it and the 8 slots' bytes after it
  BR_AI_STORED_TARGET_PARKED  = 0xAEBB,   // the slot's AI_STORED_TARGET parked for one section of the reactive walk: saved while $B3B7 stands in it (C1/870D-871A), put back at the section's end (C1/87F1-87F8); 0 at C1/FBB2
  BR_COUNTDOWN_ARRAY_BIT      = 0xAEC3,   // the countdown dispatch's one-hot array bit (word): $1000 at C1/831C, LSR per array (C1/8339, C1/8307), tested against / ORed into $B186 (C1/8324); 0 when the loop ends
  BR_PC_COUNT                 = 0xAEC5,   // the PCs in the fight: counted with the roster (FD/B268-B277; again C1/FB07-FB23 without the stolen / empty seats); 3 at FD/B344
  BR_ENEMY_SLOT_COUNT         = 0xAEC6,   // the enemy slots staged (FD/B2C9)
  BR_TURN_ORDER_COUNT         = 0xAEC7,   // the entries in TURN_ORDER: PC_COUNT + ENEMY_SLOT_COUNT (C1/FB2C-FB33); shuffle 1's modulus and bound (C1/8078, C1/8092), the ready scanner's wrap value (C1/8486)
  BR_ENEMY_TURN_SLOT          = 0xAEC8,   // the enemy slot whose turn / reaction the executor runs (C1/84CE-84D3, C1/86CB-86D2); C1/9A02 takes the attacker's block from it + 3
  BR_AI_LIST_CURSOR           = 0xAEC9,   // the cursor of AI condition 01's walk over TARGET_LIST (C1/8EB8 STX 0, C1/8EF2 INC until TARGET_COUNT); the list reset clears it 16-bit (C1/AD74 STY)
  BR_TARGET_COUNT             = 0xAECB,   // the entries in TARGET_LIST
  BR_TARGET_LIST              = 0xAECC,   // [0..10] the action's victims, FF-terminated
  BR_AI_COND_TARGET_SAVED     = 0xAED8,   // the first of two conditions' winner, TARGET_LIST[0] & 0F (C1/AF0E-AF13, with AI_COND_PAIR = 80); given back as the target at C1/AC24; the boot fills $AED8..+10 with FF (FD/B78C-B793)
  BR_ENEMY_TURN_OP            = 0xAEE3,   // the enemy turn's decoded op (C1/8D7E)
  BR_ENEMY_TURN_P1            = 0xAEE4,   // the enemy turn's decoded operand 1 (op 01: the attack selector, op 02: the tech; C1/99EE, C1/9A4C); C1/ACF2-AD05 copies it into ACTION_ID
  BR_ENEMY_TURN_P2            = 0xAEE5,   // the enemy turn's decoded operand 2: op 01's attack index (C1/99BE), the move ops' mode -> ENEMY_MOVE_REQ (C1/982D, C1/988B)
  BR_ATTACK_HEADER            = 0xAEE6,   // [0..11] the action's staged 12-byte attack / effect header (CC/213F[id * 12] by C1/D5EF, the enemy's by C1/D945); +0 the effect kind (C1/D6FA), +1/+2 by kind (power, accuracy / mask, C1/D14F), +11 the miss byte (C1/D1B5)
  BR_ROSTER_ID                = 0xAEFF,   // [combatant] the roster: a seat's character id or FF; the enemies from +3
  BR_ENEMY_ALIVE_ID           = 0xAF02,   // [slot] the enemy's id while alive, FF gone (= ROSTER_ID + 3)
  BR_STAGED_ID                = 0xAF0A,   // [combatant] the staged id, kept when ROSTER_ID goes FF: a seat's character id or FF; the enemies from +3 (= ENEMY_ID) (FD/B251, C1/86A5, C1/EA02)
  BR_ENEMY_ID                 = 0xAF0D,   // [slot] the staged enemy id
  BR_HIDDEN_FLAGS_BY_COMBATANT = 0xAF12,   // [combatant] ENEMY_HIDDEN_FLAGS indexed by combatant (= $AF15 - 3, enemies only): bit 7 hidden -- the sweeps skip it (C1/B2A0, C1/B3A8, C1/B797 `LDA $AF12,X / BIT #80`), AI op's swap shows one and hides the other (C1/9BD5-9BE8, C1/9C1A-9C1F)
  BR_ENEMY_HIDDEN_FLAGS       = 0xAF15,   // [slot] bit 7 hidden at staging (FD/B2B1), bit 6 not offered as a target (FD/B8AF)
  BR_AI_CANDIDATE             = 0xAF1E,   // the combatant the AI's candidate filter is testing; appended to TARGET_LIST when it passes (C1/AE70-AEA4; the callers' loops C1/AD7D, INC to 0B)
  BR_AI_CANDIDATE_MASK        = 0xAF1F,   // the mask the candidate filter tests the block byte at offset $0A with (C1/AE90 BIT $AF1F; no bit -> not a candidate): FF from C1/AD79, each resolver's own (C1/A584..C1/AA3A)
  BR_AI_LISTED_MARK40_COUNT   = 0xAF20,   // the candidates listed with block +$20 bit 5, their TARGET_LIST entry |= 40 (C1/AEAC-AEBB INC); 0 at each list reset (C1/AD6C, C1/A576..); C1/ADFC tests it
  BR_AI_LISTED_MARK80_COUNT   = 0xAF21,   // the candidates listed with block +$20 bit 4, their TARGET_LIST entry |= 80 (C1/AEC1-AECD INC); 0 at each list reset (C1/AD6F, C1/A579..); C1/ADAB picks the ring's variant on it
  BR_PC_ACTION_OPEN           = 0xAF22,   // 1 from a PC command's pick (C1/B968-B96A) to the end of its record clears (C1/BD6B STZ); never read
  BR_ACTION_NO_TARGET         = 0xAF23,   // the action was dropped for lack of a valid target (C1/AB72)
  BR_AI_COMMIT_STATE          = 0xAF24,   // the AI walk's state: 0 ends it, 1 after a commit (C1/975C)
  BR_COUNTDOWN_TIMER          = 0xAF27,   // [11 * array + combatant] the thirteen countdown arrays (C1/8231-828E); array 0 the stop-class status timer (C1/E006 from $B0D4), array 12 = ATB_TIMER
  BR_ATB_TIMER                = 0xAFAB,   // [combatant] the ATB timer
  BR_COUNTDOWN_FLAG           = 0xAFB6,   // [11 * array + combatant] the countdowns' flags: 0 off, 1 running, bit 7 ran out (C1/823C-8274; FD/B0D5 clears all 0x8F); array 12 = ATB_FLAG
  BR_ATB_FLAG                 = 0xB03A,   // [combatant] 0 stopped, 1 running, bit 7 ran out (C1/B947)
  BR_COUNTDOWN_EXPIRIES_LEFT  = 0xB045,   // [11 * array + combatant] the status timers' expiry counts: 0A each at the boot (FD/B0E0-B0EB, all 0x8F); a handler DECs its own at each run-out and the tenth ends the status and reloads 0A (C1/88A1-88AC)
  BR_COUNTDOWN_RELOAD         = 0xB0D4,   // [11 * array + combatant] the countdown arrays' reload bases (FD/B4EB): array 0's (stop) loads COUNTDOWN_TIMER at the onset (C1/E024-E028) and at the handler's re-arm (C1/888D); array 12 = ATB_RELOAD ($B158)
  BR_ATB_RELOAD               = 0xB158,   // [combatant] the ATB reload (FD/B807)
  BR_TURN_ORDER               = 0xB163,   // [0..10] the boot's combatant order (C1/808B)
  BR_AI_STORED_TARGET         = 0xB16E,   // [slot] the target the enemy's evaluation stored for its turn (X = AI_EVAL_SLOT; C1/989E from TARGET_LIST[0]); op 02 takes it (C1/9A64); the reactive walk parks it in $AEBB and puts $B3B7 here (C1/870D-871A, back C1/87F1). The boot's shuffles use $B16E.. as their pool first (C1/803A-80C8), FF after
  BR_COUNTDOWN_CURSOR         = 0xB179,   // [array] each countdown array's cursor into TURN_ORDER (C1/82A2-8311); [12] = $B185, the ready scanner's (C1/847E)
  BR_COUNTDOWN_DUE_MASK       = 0xB186,   // the countdown arrays with a run-out to serve (word, bit $1000 >> array; bit 0 the ATB): the cursor pass ORs an array's bit in (C1/82D9-82DF), the dispatch runs the handlers of the set bits (C1/8327 BIT) and each clears its own (C1/8895-889B ..); C1/860D-8623 clears bit 0 with no command pending; 0 at C1/8032, C1/FBC1
  BR_CMD_PENDING              = 0xB188,   // [seat] the pending latch: CMD_RECORD's byte 0 while bit 7 (C1/8570-8585)
  BR_CURRENT_ACTOR            = 0xB18B,   // the acting combatant (C1/8597, C1/8D07)
  BR_ACTION_REC_INDEX         = 0xB18C,   // the action's record index: the tech id (command record +6, C1/BB82) or the enemy's action; x 11 -> ACTION_REC_OFS (C1/D52F, C1/D7CD)
  BR_HIT_BY_STAGE             = 0xB18E,   // [0..3] the 'last hit by' record being staged: +0 the action record's byte | the actor, +1 the action, +2 its element (C1/EF39 reads), +3 0 (C1/D691-D6AB); C1/D508 copies it to $B192 + 4 * target
  BR_HIT_BY                   = 0xB192,   // [4 * combatant] every combatant's 'last hit by' record (4 bytes): HIT_BY_STAGE copied in per victim (C1/D508-D518; C1/886B); the enemies' from +12 = ENEMY_HIT_BY
  BR_ENEMY_HIT_BY             = 0xB19E,   // [4 * slot] the enemy's 'last hit by' record (= $B192 + 4 * (slot + 3), C1/D508): +0 high nibble flags / low nibble the attacker, +1 the action; AI conditions 11-14 (C1/942A-9514) and target op 04 (C1/A43D) read it
  BR_CHAR_SEAT                = 0xB1BE,   // [character id] the character's seat, FF not in the party (FD/B29A; C1/D601, C1/C762)
  BR_AI_COND_PAIR             = 0xB1CF,   // the AI section's two-condition state: 1 a second condition follows (C1/AFE9), 80 after the first's target handshake (C1/AF0D-AF18), 0 otherwise (C1/8C0C)
  BR_AI_SECTION_PTR           = 0xB1D0,   // the script section the AI's walk stands on (word, bank $CC): the enemy's script at the start (C1/AFDE), the next section's head after it (C1/B07B, C1/87E4); its second condition is at +4 (C1/B00E, C1/8756)
  BR_AI_SCRIPT_PTR            = 0xB1D2,   // the AI interpreter's pointer into the script bank $CC (word): the conditions and ops read `$CC0000,X` from it and step it (C1/AC17-AC1E, C1/871E, C1/8C53 ..); the eval loads it from the slot's turn entry (C1/8CA5)
  BR_AI_TURN_ENTRY            = 0xB1D4,   // [2 * slot] the script entry the enemy's next turn executes (word, bank $CC): the eval's choice (C1/8C9A, C1/8CC3), stepped by the turn (C1/8E72); 0 at the boot (FD/A989)
  BR_AI_COMMITTED_ENTRY       = 0xB1E4,   // [2 * slot] the script entry the slot's last evaluation committed (word; C1/8CA2, C1/8CC6): a turn whose AI_TURN_ENTRY differs steps over it with no action (C1/8D6B); 0 at the boot (FD/A989)
  BR_ATTACKER_BLOCK_OFS       = 0xB1F4,   // the attacker's staged block offset, CURRENT_ACTOR * $80 (word; C1/E9A3-E9B4), TARGET_BLOCK_OFS's pair: `$5E2D + it` is the attacker's block (C1/E98F, C1/E9DB, C1/DE9E); the victory's tech pass keeps the seat's number in it (C1/F22E-F233, read C1/F4F9, C1/F5F6, FD/ADBF)
  BR_TARGET_BLOCK_OFS         = 0xB1F6,   // the target's staged block offset, index * $80 (word; C1/E9C5-E9D1): `$5E2D + it` is the target's block (C1/E63B, C1/E77B, C1/DBAA)
  BR_FORMULA_INDEX_ADD        = 0xB1F8,   // a word two weapon formulas add to their block index (C1/E3DE LDX, C1/E464-E467 ADC); nothing in the battle's banks stores it
  BR_FORMULA_FLAGS            = 0xB1FC,   // the formula pass's flags: bit 0 no defence scaling in the tail (C1/EF30, DD0E), bit 1 the victim loop stops after one (C1/D357), bit 6 absorbed: staged as a heal (C1/EF77, DD83)
  BR_FORMULA_TARGET           = 0xB1FD,   // the victim the formula is on (C1/E9C1; C1/E006, C1/EA02, C1/E822 read it)
  BR_HIT_RESULT               = 0xB200,   // 0 hit, 80 miss
  BR_DELTA_STAGE_FLAGS        = 0xB202,   // the flags of the delta C1/EBF8 stages: bit 7 a restore ($AD89 negated), bit 6 MP instead of HP; copied to $B203 and the slot's DELTA_SLOT_FLAGS
  BR_DELTA_STAGE_FLAGS_COPY   = 0xB203,   // DELTA_STAGE_FLAGS as the stager C1/EBF8 took it (C1/EBF8-EBFC): the byte it writes to the slot's DELTA_SLOT_FLAGS (C1/EC32-EC35)
  BR_AI_COND_OP               = 0xB239,   // the condition op the AI walk dispatches (C1/AFFD, C1/871E: JSR ($B80D,X)); C1/8C43 copies it to AI_REEVAL_MARK
  BR_AI_SLOT_RING             = 0xB23A,   // [0..7] the enemy slots 0..7 in the boot's second shuffle's order, FF until drawn (C1/809B FF, C1/80AD-80C2 rand(8)); with 2+ candidates the AI takes the first TARGET_LIST entry the ring names (C1/919D, C1/9850, C1/ADB8 / ADE0)
  BR_AI_REEVAL_MARK_BY_COMBATANT = 0xB23F,   // [combatant] AI_REEVAL_MARK indexed by combatant (= $B242 - 3, enemies only): the dead-flag sweep stores FF for a gone enemy whose target is gone too (C1/B243-B255 `CPY #0003 / ... / LDA #FF / STA $B23F,Y`)
  BR_AI_REEVAL_MARK           = 0xB242,   // [slot] FF: the slot's AI is evaluated again (C1/80D8)
  BR_AI_LAST_COMMIT_STATE_BY_COMBATANT = 0xB247,   // [combatant] AI_LAST_COMMIT_STATE indexed by combatant (= $B24A - 3, enemies only): non-zero keeps the enemy out of its turn at the scanner (C1/84C0 `LDA $B247,X / BNE`)
  BR_AI_LAST_COMMIT_STATE     = 0xB24A,   // [slot] AI_COMMIT_STATE as the slot's last walk left it (C1/B025-B02C, C1/879A-87A2; STZ C1/8C14): non-zero keeps the enemy out of its turn at the scanner (C1/84C0 `LDA $B247,X` by combatant)
  BR_AI_EVAL_SLOT             = 0xB252,   // the enemy slot the AI walk is on (C1/8C09)
  BR_AI_SECTION_WALK          = 0xB263,   // [slot] the section the AI walk is on: INC per section (C1/B082, C1/87E7), 0 at the block's end (C1/B08B); AI_SECTION takes it when it differs (C1/8C6D-8CBB)
  BR_AI_SECTION_BY_COMBATANT  = 0xB268,   // [combatant] AI_SECTION indexed by combatant (= $B26B - 3): FF when the chaos bit changes (C1/B1FD, C1/B20E), with no test for a character -- theirs lands on $B268-$B26A, slots 5-7 of AI_SECTION_WALK
  BR_AI_SECTION               = 0xB26B,   // [slot] the section the last evaluation chose, FF none (FD/B7DB)
  BR_AI_SECTION_ENTRY         = 0xB273,   // the script entry a commit takes (word, bank $CC): the first past the section's conditions (C1/8C60), moved on by op 04's random pick (C1/98CE-993E); AI_TURN_ENTRY and AI_COMMITTED_ENTRY copy it (C1/8C97, C1/8CC0)
  BR_WEAPON_EFFECT_STRUCK     = 0xB29A,   // [combatant] the weapon's extra-effect selector (attacker +$46, not FF) by the target it struck (C1/E98C-E99F); eleven bytes zeroed at each effect's head (C1/D6E7, C1/D880, C1/D986); never read
  BR_ACTION_TARGET            = 0xB2AE,   // the action's chosen target, before the resolver C1/C1DD (C1/BB85 from the command record +3, C1/AC3F from TARGET_LIST; C1/C78D stages it as $9606)
  BR_RESULT_LINE_FLAGS        = 0xB2AF,   // which results lines FD/AD17 posts: bit 7 the XP (C1/F7DA / F7E5; FD/AD1A), bit 4 the TP (C1/F4A2; FD/AD32), bit 6 the gold (C1/83EA; FD/AD4F), bit 5 the drops (FD/AC43, C1/8411; FD/AD67); 0 at the boot (FD/B75E)
  BR_RESULT_SEAT_LEVELUP      = 0xB2B0,   // [seat] bit 7: the seat gained a level at this victory (C1/F81B-F820 ORA #80); the results' message 4 tests it (FD/AD9C); 0 at the boot with $B2B3.. (FD/B761 STX x3 over $B2B0-$B2B5)
  BR_RESULT_SEAT_TECHS        = 0xB2B3,   // [seat] the techs this victory taught the seat: 08 a single one (C1/F4FC-F501), 04 a dual one (C1/F5E0-F5E5), 02 a triple one (C1/F5F9-F5FE); the results' lines test it (FD/ADC2, FD/AE08, FD/AE30); 0 at the boot (FD/B761)
  BR_AI_EVALUATED_BY_COMBATANT = 0xB2B3,   // [combatant 3..10] AI_EVALUATED indexed by combatant (= $B2B6 - 3, enemies only): the dead-flag sweep zeroes it when the enemy's requested target is off the roster (C1/B258-B25A)
  BR_AI_EVALUATED             = 0xB2B6,   // [slot] 1: the slot's AI has been evaluated and waits for its turn (C1/8CEA); 0 lets the walk evaluate it again (C1/8C17 loop): cleared by the turn (C1/8E7D) and by a walk that ended with AI_COMMIT_STATE 2 (C1/B02F)
  BR_DAMAGE_BONUS             = 0xB2BE,   // the bonus the damage finisher adds to the amount, $AD89 = base * (100 - def) / 100 + it (C1/DCE0 LDA); each PC formula stores its roll (C1/E17A .. E572: E3C7 rand($30 + 1), E4B1 rand(0 .. C1/C063(+$36)))
  BR_COUNTER_ARMED            = 0xB2C0,   // the reactive walk (the counter) is armed after an action (C1/8EA3; C1/8640 tests it, C1/8C64 / C1/8D28 take the reactive entry, C1/881F STZ)
  BR_ACTION_REC_OFS           = 0xB2C3,   // ACTION_REC_INDEX * 11 (word): the offset of the action's 11-byte record (C1/D52F, C1/D7CD, C1/AAD6)
  BR_EFFECT_INDEX             = 0xB2C7,   // the action's effect being run, k = 0..2 (C1/D5B9 loop; C1/D71E INC); its deltas go to the plane $B328 + $2C * k (C1/EBF8)
  BR_EFFECT_REC_ID            = 0xB2C8,   // effect k's record id = the action record +5+k (C1/D5CD): the CC/213F header's index; bit 7 skips the effect, FF none (C1/D81D)
  BR_EFFECT_INDEX_TWIN        = 0xB2C9,   // counted beside EFFECT_INDEX, zeroed and stepped with it (STZ C1/D587, C1/D7E3, C1/D8F0; INC C1/D721, C1/D8AD, C1/D9B3); never read
  BR_ACTION_HDR_OR            = 0xB2CA,   // bits the action record ORs into ATTACKER_HDR_FLAGS for every effect (C1/D629): 20 no hit roll (record +1 bit 6), 10 no C1/DE87 gate (bit 5) (C1/D593-D5B0; the enemies' C1/D85D-D871)
  BR_EFFECT_ACTOR_SEAT        = 0xB2CB,   // the seat of effect k's participant: CHAR_SEAT[TECH_PARTICIPANTS[k]] (C1/D5FD-D60F STA; FF aborts to C1/D742); C1/D632 loads it into CURRENT_ACTOR
  BR_EXTRA_EFFECT_SEL         = 0xB2CC,   // effect k's extra-effect selector = the action record +8+k (C1/D61F): CC/2A05[3 * it] (C1/EA6F); the weapon's own, attacker +$46, replaces it for its pass (C1/EA75-EA98)
  BR_ACTION_LOOP_COUNT        = 0xB2D0,   // the action code's loop byte: the hits left of a multi-hit effect (C1/D434-D436, DEC C1/D46E), the tech check's participant k (C1/D750, INC C1/D7AC), the victory tech pass's seat (C1/F219, INC C1/F24E) and then its combo mask's index (C1/F25C, INC C1/F2D0)
  BR_TECHPASS_CHAR_ID         = 0xB2D1,   // the tech pass's character: the seat's block +0 (C1/F245-F248); indexes CC/276A and TECH_LEARN_COUNT (C1/F460, C1/F46B, C1/F3AF, C1/F504)
  BR_TECHPASS_COMBO_ROW       = 0xB2D2,   // the row of the combo table CC/2778 (5 bytes a row) C1/F25F's walk is on (STZ C1/F265, INC C1/F286); the row's learned bits are $283E + it (C1/F295)
  BR_TECHPASS_MEMBER_BITS     = 0xB2D3,   // [0..2] the party members' character bits, 80 >> id, 0 for an empty seat, sorted ascending (C1/F2DB-F36F): the pairs and the triple of them are TECHPASS_COMBO_MASK (C1/F372-F396)
  BR_DEAD_SWEEP_COMBATANT     = 0xB2D3,   // the combatant the dead-flag sweep C1/B224 is on, 0..0B (STA C1/B224, INC C1/B25D, CMP #0B C1/B263)
  BR_AI_MOVE_REQ_SAVED        = 0xB2D5,   // the enemy's ENEMY_MOVE_REQ kept across its AI's evaluation: saved at C1/86E9-86EC, put back at C1/8803-8806
  BR_TECHPASS_COMBO_MASK      = 0xB2D6,   // [0..3] the party's combo masks from the three members' character bits a, b, c: a|b, a|c, b|c, a|b|c (C1/F375-F396); C1/F25F tries only the CC/2778 rows whose mask equals one (C1/F277, C1/F2A4)
  BR_TECHPASS_LEARN_LATCH     = 0xB2DA,   // FF before each try of C1/F45F (C1/F39F), 0 when the TP pool covers the tech's countdown: a tech is learned (C1/F4BC); FF ends the seat's loop (C1/F3A7)
  BR_TP_POOL                  = 0xB2DB,   // the TP the battle earned, 24 bits: FD/ABF6 adds each kill's CC/5E06 (carry into +2, FD/ABFD); the tech pass spends it against each countdown (C1/F39A save, F4B2 CMP, F4D5 SBC, F41B restore); the results' message 1 reads it (FD/AD39-AD43); 0 at the boot (FD/B758)
  BR_TECHPASS_ROW_MASK        = 0xB2DE,   // the matched combo row's mask, TECHPASS_COMBO_MASK[$B2D0] (C1/F2A4-F2AB STA); C1/F539 shifts it out bit by bit to gather the members' TECH_LEARN_COUNTs into TECHPASS_MEMBER_LEVELS
  BR_TECHPASS_COMBO_BIT       = 0xB2DF,   // the bit of the combo row's tech being tried in the row's learned byte: 80 at C1/F562, LSR per tech (C1/F60E); tested C1/F56A, ORed in when learned (C1/F5C4)
  BR_TECHPASS_COMBO_LEFT      = 0xB2E0,   // the combo row's techs left to try: the CC/2778 row's +2 (C1/F2BD), DEC per tech until 0 (C1/F615-F61F)
  BR_TECHPASS_MEMBER_LEVELS   = 0xB2E1,   // [0..3] the combo's members' single-tech counts (TECH_LEARN_COUNT of each character in the row's mask, character 0 first), FF-terminated (C1/F54C, C1/F55D); compared with the tech's requirements (C1/F57F)
  BR_TECHPASS_REQ_FAIL        = 0xB2E9,   // 0 before each combo tech's requirement check (C1/F57A), FF when a member's count is under the tech's requirement (C1/F59D); nothing reads it
  BR_TECH_PARTICIPANTS        = 0xB2EA,   // [0..2] the tech's participants: character ids from CC/249F[3 * group], FF none (C1/D55B; C1/D5FD maps each through CHAR_SEAT); an enemy tech's co-targets' ids at +1 / +2 (C1/9A3D..)
  BR_RESOLVED_TARGET_COUNT_SAVED = 0xB2ED,   // RESOLVED_TARGET_COUNT kept across the action's effects and hits: saved at C1/D5B6 (D447, D7FF, D90C), restored before each (C1/D5BA, D456, D803, D910)
  BR_TECHPASS_COMBO_TECH      = 0xB304,   // the combo tech id being tried: the CC/2778 row's +1 (C1/F2B4), INC per tech of the row (C1/F601); x 11 into CC/1BEB (C1/F5A7), stored in the learned lists (C1/F5D4, C1/F5F0)
  BR_LEARNED_DUAL_TECHS       = 0xB305,   // [0..9] the dual techs learned at this victory, FF-padded (C1/F205-F210 fill; C1/F5D0-F5DA appends at $B30F); the results' message 6 reads them (FD/AE14)
  BR_LEARNED_DUAL_CURSOR      = 0xB30F,   // the cursor into LEARNED_DUAL_TECHS: the learn pass appends at it (STZ C1/F215, C1/F5D0 `LDA $B30F / TAX`, C1/F5DA INC); the results zero it (FD/AD17) and step it over the list for message 6 until FF (FD/AE10-AE28)
  BR_LEARNED_TRIPLE_TECH      = 0xB310,   // the triple tech learned at this victory, FF none (C1/F212, C1/F5F3); the results' message 7 reads it (FD/AE37)
  BR_SEAT_MAX_HP_SAVED        = 0xB316,   // [2 * seat] the seat's max HP word (block +5, $5E32 / $5EB2 / $5F32) kept at the boot before the accessory raises it (C1/FD27-FD38; C1/FEB8); the victory C1/83BB-83CF and the common exit C1/8425-8434 put it back
  BR_RNG_DRAW_COUNT           = 0xB31E,   // the count of the ranged draw C1/AF22, stashed across its BATTLE_FLAGS bit-5 test (C1/AF35 STA, C1/AF42 LDA / CMP #00); the twin entry does the same (C1/AF8C, C1/AF99)
  BR_DEMO_FLAG_SAVED          = 0xB31F,   // BATTLE_FLAGS bit 5 (the demo battle) saved and cleared for the boot's shuffles (C1/8019-8029), ORed back at C1/80EB-80F1
  BR_AI_SLOT_COUNTER          = 0xB320,   // [slot] the enemy's AI counter: turn op 0D's flag 40 clears it and 04 INCs it (C1/9DE2-9DE9, C1/9E21-9E2A); AI condition 07 compares it with its operand (C1/909A, C1/90A8); 0 at the boot (FD/B7AA)
  BR_DELTA_SLOT_VALUE         = 0xB328,   // [0x2C * effect + 4 * target] the staged delta slot's signed word (its flag byte is DELTA_SLOT_FLAGS at +3): C1/EBF8 stores STAGE_AMOUNT there (C1/EC2C), the apply loop adds it to the HP / MP (C1/EC9D, C1/ED2B); FD/ACFF clears
  BR_DELTA_SLOT_FLAGS         = 0xB32B,   // [0x2C * effect + 4 * target] the staged delta slot's flag byte (the slot's word is at -3, $B328): bit 6 MP not HP (C1/EC85), bit 5 the slot is dropped by the pre-pass (C1/EC39); written from $B203 (C1/EC32)
  BR_ENEMY_TURN_VERDICT       = 0xB3B8,   // the enemy turn handler's verdict (JSR ($B88D,X), C1/8D88): 0 the action (C1/8DA4), 1 straight to the play C1/AC57 (C1/8E47), 2 no action (C1/8E4A)
  BR_PC_VICTIM_MARK           = 0xB3B9,   // 1: an enemy's action took a PC for its first victim ($AD8E < 3: C1/99DF-99E8, C1/9B0D-9B13, C1/A116, C1/A35E); FD/AC6E runs its pass over the victims $B3AC only then (LDA / BEQ) and clears it (FD/ACEA); 0 at C1/8465
  BR_SEAT_ACCESSORY           = 0xB3BA,   // [seat] the seat's accessory id, its block +2A (FD/AE9E; $B3BD counts the A9s): C1/CBF6 scales a tech's MP cost by it (A2 half, A3 quarter; C1/CBC9, C1/CC11, C1/CC44), FD/B56E tests B3
  BR_ACCESSORY_A9_COUNT       = 0xB3BD,   // the count of seats wearing accessory A9 (FD/AE99 STZ, INC FD/AEA6 / AEB3 / AEC0); non-zero: FD/B201 adds the XP total $B28C to $B2A5 and zeroes it
  BR_STEAL_MARKER             = 0xB3BF,   // the Charm roll's marker: 0 at the start (C1/E9D5, C1/D52C), +1 an item taken (C1/EA35 / EA4B), FE the roll missed (C1/E9F9), FF nothing to take (C1/EA67)
  BR_COUNTDOWN_PASS_COMBATANT = 0xB3C0,   // the countdown pass's combatant cursor, its timer index mod 11 (the index is $B3C4): INC and wrap at 0B (C1/8277-8281), the STOP redirect reads it (C1/8246); 0 at C1/8236, C1/FD55
  BR_COUNTDOWN_PASS_INDEX     = 0xB3C4,   // the countdown pass's timer index 0..8E over the 143 flags $AFB6 / timers $AF27 (word; C1/823C LDX, C1/8284-8288 INX / STX; 0 at C1/8239); it is left at 008F
  BR_ENEMY_TURN_MSG           = 0xB3C7,   // the enemy turn op's message operand (ops 0A C1/9CB3, 0B C1/9D1B, ...), posted with the action (C1/9D07, C1/A136)
  BR_TECH_CHECK_FAIL          = 0xB3C8,   // FF: the tech's participants check failed -- a participant locked ($A0D1), short of MP or +1E bit 3 (C1/D7B8); 0 when all pass (C1/D7BF); C1/BBDC drops the tech on it
  BR_CMD_CLASS                = 0xB3C9,   // the running command's class, its record's byte 1 (C1/BA4E), 80 for the forced physical (FD/AB67 confuse, FD/AB93 berserk); with bit 7 clear a failed tech check skips the formula (C1/D57A -> C1/D742)
  BR_LEARNED_TECH_CURSOR      = 0xB3CC,   // the index into LEARNED_SINGLE_TECHS (word): seat * 8 at the seat's start (C1/F224-F22B STX), INC per learned tech (C1/F514); the results' message 5 walks it again from seat * 8 (FD/ADCA-ADD0, FD/ADF8-ADFC)
  BR_LEARNED_SINGLE_TECHS     = 0xB3CE,   // [8 * seat + n] the single techs each seat learned at this victory, the tech ids (TECH_LEARN_COUNT + CC/276A's base, C1/F504-F511), FF ends a seat's run; the results' message 5 reads them (FD/ADD7, FD/ADEC)
  BR_CRIT_RNG_INDEX           = 0xB3E6,   // the critical hits' RNG stream index (C1/800F)
  BR_CMD_PARTICIPANT_MARK     = 0xB3E7,   // [seat] 1: the seat takes part in the command being checked: its owner and each nibble != F of the record's byte 5 (C1/B9B8-B9F7; FD's B58E-B594 pass the same way)
  BR_CMD_GROUP_SEATS          = 0xB3EB,   // [3 * seat + member] the disabled sweep's command groups, 3 bytes a seat: the seat itself, then the co-actors the command record's byte 5 names by nibble; FF none (C1/B575-B636); a disabled member marks the group in CMD_PARTICIPANT_MARK (C1/B639)
  BR_CMD_OWNER_SEAT           = 0xB3F4,   // the seat whose command the executor runs, CURRENT_ACTOR at its start (C1/B9C1 LDA $B18B / STA); C1/BCF9 puts it back in CURRENT_ACTOR to clear the owner's command record +1 +2 +3 +6 (FD/A849[2 * it])
  BR_MSG_STRIP                = 0xB400,   // [k] the message window's text strip as the VWF draws it, 0x400 bytes, a half a frame sent to VRAM (CD/0239 clears it, CD/0694-06AF)
  BR_FX_SHAPE_HALF_CHORD      = 0xB800,   // [row] the shape op 8B's half-chord table: the circle's half-width per row out from the centre, built by CD/31AA (`STA $B800,Y` CD/31C8) and read by the shape fills (CD/3212.., `CMP $B7FF,Y` skips a repeated row)
  BR_FX_SHAPE_ROWS            = 0xB900,   // [2 * row] the shape op's row table, a left / right edge pair a row ([cx - h, cx + h] clamped 0..FF): the upper half from $B9FE down to $B900 (X = FE down by two; CD/3218.. STA $B900,X / CD/3229.. STA $B901,X), the lower half streamed from the centre $BA00 up; the placers copy rows around $BA00 into the window lines (CD/3616); CD/1F8B fills it flat
  BR_INIDISP                  = 0xBB00,   // the battle's INIDISP shadow: the NMI writes it to $2100 (CD/0922, CD/0AC4; halved CD/0912); 0F at the boot (CD/0D24); the demo abort walks it down a step a frame (CF/E6F4); the exit hands it on in $45 (CD/0423)
  BR_BG1_EXTRA_SCROLL         = 0xBB01,   // X and Y (words) the scroll refill adds to BG1's place beside the shake (CD/06D0, CD/06DD); only the boot writes them, 0 (D1/F23C)
  BR_COLRAMP_REC              = 0xBB05,   // [4 * record] the per-line colour ramp's records, HDMA channel 5's four-byte units CGWSEL CGADSUB COLDATA SETINI, $BB05..$BC84 = three 0x20-record blocks B / G / R (CD/2D51-2DCA builds; the channel's table points lines at $BB05 / $BBE5)
  BR_COLRAMP_COLDATA          = 0xBB07,   // [4 * record] the per-line colour ramp's COLDATA byte: byte 2 of HDMA channel 5's four-byte records $BB05..$BC84 (CGWSEL CGADSUB COLDATA SETINI); three 0x20-record blocks B / G / R (| 80 $BB07, | 40 $BB87, | 20 $BC07; CD/2D51-2DCA), E0 by 80 10 (CD/2B45), rotated by 80 01 (CD/2D1F)
  BR_DEMO_EXIT_MARK           = 0xBB80,   // 80 when the demo battle's button exit has faded out, just before the reset (CF/E6FD-E702 JML C0/FF00); never read
  BR_BGSC_SHADOW              = 0xBC85,   // the arena lines' BG1SC, then +1 BG2SC, +2 BG3SC, +3 BG4SC, fed by HDMA channel 0: the boot copies $2C56 / $2C57 / $2C59 and +2 from $2C58 (CD/0CA1-0CBF, CD/0CF6; $2A21 bit 0 clears BG2SC's bit 0); an effect load sets +2 = 7C (CD/0F8F)
  BR_ARENA_BG1_SCROLL_REC     = 0xBC89,   // [4 * record] the arena lines' BG1 scroll records for HDMA, 32 of them: the H word, then at +2 the V word, from $2C70 / $2C72 (CD/0CC2-0CF0 at the boot, CD/06B4 / CD/0706 per frame with the shake)
  BR_ARENA_BG2_SCROLL_REC     = 0xBD09,   // [4 * record] the arena lines' BG2 scroll records for HDMA, 32 of them: the H word, then at +2 the V word, from $2C74 / $2C76 (CD/0CC2-0CF0 at the boot, CD/06B4 / CD/0706 per frame with the shake)
  BR_ARENA_BG3_SCROLL_REC     = 0xBD89,   // [4 * record] the arena lines' BG3 scroll records for HDMA, 32 of them: the H word, then at +2 the V word, from $2C78 / $2C7A (CD/0CC2-0CF0 at the boot, CD/06B4 / CD/0706 per frame with the shake)
  BR_PPU_STAGE_TM             = 0xBE89,   // the staged TM (main screen), then +1 TS, +2 TMW, +3 TSW; D1/E7AF commits the four to the HDMA table $BE8D (CD/0CFC from $2C66; ops 9D CD/3032, A0 CD/3017)
  BR_PPU_HDMA_TM              = 0xBE8D,   // the committed TM, then +1 TS, +2 TMW, +3 TSW: the record HDMA channel 4 feeds the arena's lines from; D1/E7AF-E7B8 copies PPU_STAGE_TM's four here every NMI
  BR_PPU_STAGE_CGWSEL         = 0xBE91,   // the staged CGWSEL, then +1 CGADSUB, +2 COLDATA, +3 SETINI; D1/E7BB commits the four to the HDMA table $BE95 (CD/0D0B from $2C6A; CD/0F3C 0; ops 93 CD/2F78, 9A CD/308E, 9B CD/3088; +2 := $C866 CD/08DB)
  BR_PPU_HDMA_CGWSEL          = 0xBE95,   // the committed CGWSEL, then +1 CGADSUB, +2 COLDATA, +3 SETINI: the record HDMA channel 5 feeds the arena's lines from; D1/E7BB-E7C4 copies PPU_STAGE_CGWSEL's four here every NMI
  BR_BGMODE                   = 0xBE99,   // the BGMODE shadow, fed to $2105 by HDMA with MOSAIC after it (CE:EEF8's table); the boot copies $2C6E (CD/0D11), an effect load sets 49 (CD/0F96), program op B0 sets it (CD/20EF)
  BR_MOSAIC                   = 0xBE9A,   // the MOSAIC value, fed to $2106 by HDMA (CD/0A91-0A9B); program op 90 steps its nibbles (CD/2EF7); the boot copies $2C6F (CD/0D02)
  BR_BAND_MAP_BASES           = 0xBE9B,   // [layer] the map base each of the four layers takes on the lines of the HUD strip and the message window: 78, the one map both are drawn in (D1/F2C3)
  BR_BAND_TOP_BG1_SCROLL      = 0xBE9F,   // the scroll record of BG1, the windows' frames, on the HUD strip's lines with the strip at the top: 0, 77 (D1/F353)
  BR_BAND_BOTTOM_BG1_SCROLL   = 0xBEA3,   // the same with the strip at the bottom: 0, FFDF (D1/F35C)
  BR_BAND_BG2_SCROLL          = 0xBEA7,   // the scroll record of BG2 on the strip's lines, the strip at either place (D1/F356); the band does not show BG2
  BR_BAND_TOP_TEXT_SCROLL_REC = 0xBEAB,   // [BR_SCROLL_X / _Y(, line)] the scroll records of BG3, the text, one for each of the strip's 48 lines with the strip at the top: Y is -4 and grows by 4 after line 19 and after every 12 more, so each 12 lines skip 4 of the map (D1/F388)
  BR_BAND_BOTTOM_TEXT_SCROLL_REC = 0xBF6B,   // the same 48 with the strip at the bottom, 98 (152 lines) less in Y (D1/F388)
  BR_BAND_LAYERS              = 0xC02B,   // the layers shown on the strip's and the message window's lines: TM, TS, TMW, TSW, each 05, the frames BG1 and the text BG3 (D1/F37D)
  BR_BAND_RAMP_REC            = 0xC02F,   // [4 * record] the HUD band's per-line colour records, HDMA channel 5's four-byte units CGWSEL CGADSUB COLDATA SETINI, 72 of them $C02F..$C14E: D1/F83D clears the block and builds 24 one-line records CGADSUB 01 / COLDATA hi(E8AB - 55k), 24 with 81 / hi(E055 + 55k), 12 + 12 more from $C0EF / $C11F with steps of AA, and the two ends' COLDATA E0
  BR_MSG_WINDOW_RAMP_REC      = 0xC0EF,   // [4 * line] the message window's 24 colour records, laid out as BAND_RAMP_REC, whose 48 records for the strip end here
  BR_BAND_BGMODE              = 0xC14F,   // the HUD band's own BGMODE shadow, then +1 its MOSAIC: the HDMA table CE:EEF8 builds points the band's lines here and the arena's at BGMODE / MOSAIC; 09 and 00 at the boot (D1/F345-F34D)
  BR_WINDOW_TOP               = 0xC151,   // [0..3] the committed top window record W1 left / right, W2 left / right: the NMI copies WINDOW_TOP_STAGE here (CD/08E1-08EA); FF00 FF00 at the boot (D1/F31F-F32B)
  BR_WINDOW_TOP_STAGE         = 0xC155,   // [0..3] the staged top window record W1 left / right, W2 left / right: the NMI commits it to $C151..$C154 (CD/08E1-08EA); ops 94 / 98 set it FF00 / 00FF / FFFF (CD/2F94, CD/309F-30AD); FF00 at the boot (D1/F31F)
  BR_FX_LINE_ABOVE_A          = 0xC15D,   // the record of the line above buffer A's first: what writes each of its values on two lines starts here (CD/1FE6, D1/EF63)
  BR_FX_LINE_BUFFER_A         = 0xC161,   // [4 * line] the per-line double buffer A, 4 bytes a line, shown while $7C is odd (B = $C4E1): the windows' W1L W1R W2L W2R for HDMA channel 7 (CD/0AEE, CD/38B6), or BG3's H / V scroll words under preset 87 0A (CD/1FC8); FF 00 pairs at the boot
  BR_FX_LINE_BUFFER_B         = 0xC4E1,   // [4 * line] the per-line double buffer B, 4 bytes a line, shown while $7C is even (A = $C161; the writers fill the one not shown): FF 00 pairs at the boot (D1/F3C4 STA $C161,X / STA $C4E1,X, X < $380)
  BR_WINDOW_REG_STAGE         = 0xC861,   // [0..4] the staged window registers W12SEL, W34SEL, WOBJSEL, WBGLOG, WOBJLOG: the NMI writes the five to $2123 $2124 $2125 $212A $212B (CD/08B8-08D7); ops 94 CD/2FA7, 95, 96, 98, 99 set them; STZ at the boot (D1/F331)
  BR_COLDATA_REQ              = 0xC866,   // the COLDATA value the program keeps: op 9C sets it or steps its 5-bit field, saturating (CD/303B-307A); the NMI copies it into the staged $BE93 (CD/08DB); E0 at the boot (CD/0D1F)
  BR_HDMA_TABLES              = 0xC867,   // [BR_HDMA_TABLE(k)] the nine tables that say which record each screen line takes, three bytes an entry (lines, record address), copied from a preset by CE/EE6E: map bases, BG1, BG2, BG3 scroll, layers, colour math, mode, and the windows' two
  BR_HDMA_ENTRY1_LINES        = 0xC86A,   // [0x2D * table] the line count of entry 1 (three bytes an entry) of the nine HDMA tables $C867 + $2D k: the HUD band's step takes a line from it and from entry 3's ($C870) and gives two to entry 2's ($C86D) -- CD/053E DEC opening, CD/0579 INC closing
  BR_HDMA_TBL_BAND_LINES      = 0xC86D,   // [0x2D * table] the line count of entry 2, the strip band, in each of the nine HDMA band tables at $C867 (stride $2D): += 2 an open step (CD/0541), -= 2 a close step (CD/0577)
  BR_HDMA_TBL_GAP_BELOW_LINES = 0xC870,   // [0x2D * table] the line count of entry 3, the gap below the band, in each of the nine HDMA band tables at $C867 (stride $2D): DEC an open step (CD/054A), INC a close step (CD/0577)
  BR_HDMA_WINDOW_TABLE_EVEN   = 0xC9A2,   // the windows' table on the frames NMI_FRAME_COUNT is even, over FX_LINE_BUFFER_B (CD/0AEE)
  BR_HDMA_WINDOW_TABLE_ODD    = 0xC9CF,   // the windows' table on the odd frames, over FX_LINE_BUFFER_A (CD/0AEE)
  BR_FX_LAYOUT_ROW            = 0xC9FC,   // [0..5] the effect's layout row D1:A233[6 * fx] (CD/11B8): +0 the blocks left & 3F (CD/1097, DEC CD/11AF), bit 6 the sheet base's bit 8 (CD/0F7A); +1 the sheet base (CD/0F75); +2 the layout's index (word, D1:A575; INC CD/11A9); +5 the rows a block (CD/109F)
  BR_MSG_BELOW_BG1_SCROLL     = 0xCA02,   // the scroll record of BG1, the message window's frame, with the window at the bottom of the picture: 0, FF27 (D1/F362)
  BR_MSG_ABOVE_BG1_SCROLL     = 0xCA06,   // the same with the window at the top: 0, D7
  BR_MSG_BG2_SCROLL           = 0xCA0A,   // the scroll record of BG2 on the message window's lines, at either place: 0, D7; the window does not show BG2
  BR_MSG_BELOW_TEXT_SCROLL    = 0xCA0E,   // the scroll record of BG3, the message's text, with the window at the bottom: 0, 0D
  BR_MSG_ABOVE_TEXT_SCROLL    = 0xCA12,   // the same with the window at the top: 0, BD
  BR_FX_BLOCK_UPLOAD_QUADRANT = 0xCA16,   // the BG3 quadrant the next block upload goes to: CD/0607 takes VRAM CD:05FF[2 * it] ($7C00 $7C10 $7E00 $7E10) and clears it (CD/060F-0614); program op B7 sets it (CD/1F4D)
  BR_FX_BLOCK_UPLOAD_REQ      = 0xCA17,   // an effect program's BG3 tile-block request is pending: the NMI uploads the block at $CA18 (CD/0607) and clears it (CD/060C); INC by ops 00-7E (CD/168C)
  BR_FX_BLOCK_UPLOAD_SRC      = 0xCA18,   // the requested block's address in $7E (word): D000 + ((op + FX_PROG_BLOCK_OFFSET) << 9) by ops 00-7E (CD/1674-1680); the NMI's upload CD/0607 reads it
  BR_HDMAEN_VALUE             = 0xCA1D,   // the HDMA enable mask the NMI writes to $420C (CD/08FB LDA $CA1D / STA $00420C); FF at the boot (D1/F2A6)
  BR_HUD_BAND_MODE            = 0xCA1E,   // the HUD band animator's mode: 0 still (CD/05B5)
  BR_HUD_BAND_STEPS           = 0xCA1F,   // the HUD band animator's steps left: seeded 17 (CD/0507, CD/0529), DEC a step (CD/05BE open, CD/05E5 close)
  BR_FRAME_WAIT_FLAG          = 0xCA20,   // the main thread's frame wait: CD/3E7E (and CD/3E58) INC it and spin through CD/3E44 until the NMI's tail clears it (D1/E88D STA $7ECA20); STZ at the boot (D1/F2AF)
  BR_HUD_SIDE_WANTED          = 0xCA21,   // the band layout's side wanted, 0 / 1: the boot's $EC & 1 (D1/F1DF), toggled with $EC by the Y press (CD/093A-0967); D1/FE4C installs it
  BR_HUD_SIDE_INSTALLED       = 0xCA22,   // the band layout's side the HDMA preset was installed for (D1/FE4C-FE54 from HUD_SIDE_WANTED); an addend of the preset index (D1/FE5E, CD/05D7)
  BR_HUD_SIDE_KEY_LATCH       = 0xCA23,   // the side toggle's press latch: 1 once a Y press ($F8 bit 0) has flipped HUD_SIDE_WANTED / $EC (CD/0959-096B), STZ while the key is up (CD/0970); STZ at the boot (D1/F1EE)
  BR_TILEMAP_UPLOAD_REQ       = 0xCA24,   // the V-IRQ service's tilemap upload request (D1/FE5E)
  BR_HDMA_PRESET_BASE         = 0xCA25,   // the HDMA band preset's base: D1/FE5E installs CE/EE6E[$CA25 + HUD_SIDE_INSTALLED + MSG_WINDOW_PRESET] on a TILEMAP_UPLOAD_REQ (08 at rest, 0C / 0E the close CD/051E, CD/03E3)
  BR_VRAM_POST_REQ            = 0xCA26,   // a queued VRAM post waits: CD/3ED2 INCs it per chunk and waits a frame; the NMI's CD/3EB4 ships the chunk ($CA27 source, $CA2A length, $CA2C address) and clears it (STZ CD/3ECA); STZ at the boot (D1/F2A4)
  BR_FX_PROG_ACTIVE           = 0xCA32,   // [16 * slot] the effect program slot runs (INC at the arm CD/15D5-1603; STZ by op FF, CD/1691); the runner CD/1609 skips an idle slot (CD/1620)
  BR_FX_PROG_PTR              = 0xCA35,   // [16 * slot] the program slot's read pointer in bank D1 (word; the bank at +2): the header's address + 1 at the arm (CD/15FD), saved at a frame's end (CD/166C, CD/1686), loaded into $40 by CD/1655
  BR_FX_PROG_DIVIDER          = 0xCA38,   // [16 * slot] the program slot's per-frame divider: the header byte's low nibble (CD/15EE-15F2), op 81 sets it (CD/2DCB); reloads FX_PROG_DIVIDER_COUNT (CD/162A)
  BR_FX_PROG_DIVIDER_COUNT    = 0xCA39,   // [16 * slot] the program slot's divider countdown: the runner's `DEC / BNE` skips the slot's frame (CD/1625), reloaded from FX_PROG_DIVIDER (CD/162D); INC at the arm (CD/15F5), op 81 (CD/2DD2)
  BR_FX_PROG_BLOCK_OFFSET     = 0xCA3A,   // [16 * slot] added to a block request's op 00-7E (CD/1675): op 85 clears it (CD/2EDA), op 86 INCs it per pass and clears it on exit (CD/2EEA, CD/2EEE)
  BR_FX_PROG_DROP_PHASE       = 0xCA52,   // [16 * slot] the eased drop's phase (word): != 0 the speed climbs and the distance shrinks, 0 the reverse; a carry clears it, a borrow INCs it (D1/F559-F593); op CD arms 0 (CD/1AFF); cleared at the load (CD/0D3A)
  BR_FX_PROG_DROP_START_Y     = 0xCA54,   // [16 * slot] the eased drop's starting Y (word): op CD latches FX_PROG_OFFSET_Y into it (CD/1B18); D1/F559's step makes the offset Y = it + the distance $CA80,X, minus for the slot at $10 (D1/F5B3, D1/F5BF)
  BR_FX_PROG_ANCHOR_X         = 0xCA5A,   // [16 * slot] the program slot's anchor X (word): its point is anchor + offset (CD/2C16); set by ops AA (CD/1C32), C4 / C5 (CD/1D26); slot 0's feeds BG3's scroll
  BR_FX_PROG_ANCHOR_Y         = 0xCA5C,   // [16 * slot] the program slot's anchor Y (word) (CD/1C32, CD/1D44)
  BR_FX_PROG_OFFSET_X         = 0xCA5E,   // [16 * slot] the program slot's offset X (word), added to its anchor; op 82 steps it (CD/2DD6)
  BR_FX_PROG_OFFSET_Y         = 0xCA60,   // [16 * slot] the program slot's offset Y (word), added to its anchor (ops 82 CD/2DD6, CD CD/1AEB)
  BR_FX_PROG_LOOP_HEAD        = 0xCA72,   // [16 * slot] the program slot's loop head (word): the address of op 83 / 85's count byte (CD/2EAE, CD/2ED4), where ops 84 / 86 go back while FX_PROG_LOOP_COUNT is not 0 (CD/2EBC, CD/2EE5)
  BR_FX_PROG_LOOP_COUNT       = 0xCA74,   // [16 * slot] the program slot's loop counter: op 83 / 85 load operand + 1 (CD/2EA2, CD/2EC8), op 84 / 86 DEC and go back to $CA72 while not 0 (CD/2EB5, CD/2EDE)
  BR_FX_PROG_CALL_RETURN      = 0xCA75,   // [16 * slot] the program slot's call return address (word): op 91 stores $40 + 1 and jumps (CD/2F55), op 92 reloads $40 from it (CD/2F65)
  BR_FX_PROG_LINE_ANGLE       = 0xCA77,   // [16 * slot + window] the half-plane op 97's angle (window 2's at +1): set from b0 with b2 bit 7 (CD/30DA), else += b1 (CD/30D3-30E5); CE:F28E[it] is the segment in FX_LINE_SEGMENT
  BR_FX_PROG_Y_STEP_INDEX     = 0xCA79,   // [16 * slot] the cursor into the signed step table CE:F1D2: 80 0B subtracts and 80 0A adds CE:F1D2[it] to FX_PROG_OFFSET_Y and INCs it (CD/2BAA-2BCE, CD/2BD4-2BF8)
  BR_SCROLL_REFILL_MODE       = 0xCA92,   // which routine refills the per-line scroll records each frame, 0-3 (CD/06B4 `JMP ($06BC,X)`): the runner's 0 / 1 (CD/161A from FX_PROGRAM_ID) or a program op's 2 / 3 (CD/1880, CD/25BA, CD/262B)
  BR_FX_SLOT_PROGRAM_ID       = 0xCA93,   // [slot 0..1] the effect's two program ids, FF none: D1:6240[4 * fx + 0 / 1] (CD/0F4F-0F5C, the 4-byte copy runs on into FX_PALETTE_ID); CD/0D4C arms slot k from it (CD/15D5, D1:646C[2 * id])
  BR_FX_PALETTE_ID            = 0xCA95,   // [0..1] the effect's two palette ids A / B, FF none: D1:6240[4 * fx + 2 / 3] (CD/0F4F-0F5C); CD/1004 loads D1:6002[8 * id] into CGRAM $2032 / $203A on both pages; ops B9 / D2 set both and reload (CD/1F3C, CD/1AB2)
  BR_FX_LINE_SEGMENT          = 0xCA9B,   // [0..3] the half-plane op's segment x0 y0 x1 y1: CE:F28E[angle] and the screen centre (80, 70), the top point first (CD/30EB-3105); CD/3134 keeps its signs and deltas at +4..+7
  BR_FX_LINE_ANGLE            = 0xCAA3,   // the half-plane op 97's angle in hand: the slot's FX_PROG_LINE_ANGLE after the step (CD/30E8); CE/EA7E fills the side of FX_LINE_SEGMENT it faces (CE/E890, CE/E987, CE/EAA4..)
  BR_FX_SHAPE_RADIUS          = 0xCAA4,   // [shape] the window shape's radius (ops 8A set CD/2FED, 89 step CD/2FBC, 8B draw CD/2FB7 / CD/31AA; D3-D5 and F0 grow, shrink and test it)
  BR_FX_SHAPE_CENTRE_X        = 0xCAA6,   // [shape] the window shape's centre X (ops 8A set CD/2FFB, 89 step CD/2FC2, AB from a bound point CD/24FE; the fills and B5 read it)
  BR_FX_SHAPE_CENTRE_Y        = 0xCAA8,   // [shape] the window shape's centre Y (ops 8A set CD/3003, 89 step and cap at D3 CD/2FCC, AB from a bound point CD/2504)
  BR_FX_SHAPE_DRAWN           = 0xCAAA,   // the shape record op 8B draws, its operand (STA CD/3189): the builders index $CAA4.. / FX_SHAPE_KIND with it (CD/3191, CD/31AA, CD/3202..CD/35FE)
  BR_FX_LAYOUT_STRIDE         = 0xCAAB,   // the block layout's stride byte (word, AND #00FF; CD/10B1-10B6): bit 7 one stream byte per tile, cycling every 32 (CD/111E); else the stream pointer += it per present tile (CD/113A)
  BR_FX_LAYOUT_CYCLE_COUNT    = 0xCAAD,   // the cycling stride's tile counter: STZ CD/107F, INC per present tile and the stream steps back 0x20 when & 1F is 0 (CD/111E-1133); the block's presence masks follow at +1..+0x20 (`STA $CAAD,Y` Y = 1.. CD/10BC, read from $CAAE CD/10EC)
  BR_FX_SHEET_CURSOR          = 0xCACE,   // the sheet the effect loader is on: CD/1323 / CD/1314 start it at $987A / $987B and INC per sheet until $CACF = $CAD0 (CD/1359); CD/0F9F's loop counts with it too
  BR_FX_SHEET_VRAM_SLOT       = 0xCACF,   // the VRAM slot the effect loader's sheet ships to, CD:1308[2 * it] = 0C00..1600: 0 / 4 at the start (CD/1323, CD/1314), INC with FX_SHEET_CURSOR per sheet until it reaches $CAD0 (CD/1359-135F)
  BR_FX_SHEET_VRAM_SLOT_END   = 0xCAD0,   // the VRAM slot the effect loader stops at: 4 for the first set (CD/132B), 6 for the second (CD/131E); FX_SHEET_VRAM_SLOT counts up to it (CD/1362 CMP)
  BR_FX_SHAPE_KIND            = 0xCAD1,   // [shape] the window shape's number 0..5, the index of op 8B's dispatch CD:319E (CD/3191); ops 8A (CD/2FF2) and BD (CD/1E36) set it from b >> 4
  BR_BOOT_NMI_STEPS_ON        = 0xCAD3,   // non-zero: the boot's NMI runs the upload step machine (CD/0AAF LDA / BEQ over JSL C1/000F = CC/E000); INC at the end of the boot's init (D1/F40D), STZ D1/F24D
  BR_FX3D_X                   = 0xCAD4,   // [object] the 3-D object's centre X; the block $CAD4..$CAFD holds two objects interleaved, object 1 at the odd address (ops A2 CD/278E, A3 CD/2717)
  BR_FX3D_Y                   = 0xCAD6,   // [object] the 3-D object's centre Y (ops A2 CD/278E, A3 CD/2717)
  BR_FX3D_Z                   = 0xCAD8,   // [object] the 3-D object's depth term: STZ by op A7 (CD/2677), += dz by ops A8 / BC (CD/27D1, CD/1E45), `$CB0A := it` in the projection (CD/28B3)
  BR_FX3D_RADIUS              = 0xCADA,   // [2 * vertex + object] the 3-D object's three vertex radii (ops A2 CD/27A0, A4 CD/26E0, C2 CD/1D56; CD/2843 projects radius and angle per vertex)
  BR_FX3D_SCALE_ANGLE_X       = 0xCAE0,   // [object] the 3-D object's X scale angle: CE:F48E[it] scales each vertex's x in the flat projection CD/28D2 (CD/2916, CD/3DC3); 40 at the init (CD/27BA), op A3 steps it (CD/2717)
  BR_FX3D_SCALE_ANGLE_Y       = 0xCAE2,   // [object] the 3-D object's Y scale angle: CE:F48E[it] scales each vertex's y in the flat projection CD/28D2; 40 at the init (CD/27BF), op A3 steps it (CD/2717)
  BR_FX3D_VERTEX_ANGLE        = 0xCAE4,   // [2 * vertex + object] the 3-D object's three vertex angles, C0 / 15 / 6A at the init (CD/27AB; ops A3, A4, C6 step or set them)
  BR_FX3D_TRI_X               = 0xCAEA,   // [4 * vertex + object] the object's projected triangle, X of vertex i (CD/284E; op AF takes the PCs' positions CD/20F6; ops A1 / AE fill a window from it CD/2952, CD/2173)
  BR_FX3D_TRI_Y               = 0xCAEC,   // [4 * vertex + object] the object's projected triangle, Y of vertex i (CD/2858, CD/2108)
  BR_FX3D_ROTATION            = 0xCAF6,   // [2 * axis + object] the 3-D object's three rotation angles a / b / c (ops A7 CD/2660 set, BC CD/1E45 and A8 CD/280B step, BA CD/1E9E spins; CD/28B9 hands them to the rotation CD/3C8F)
  BR_FX3D_SCALE               = 0xCAFC,   // [object] the 3-D object's scale: FF by ops A7 (CD/267A) and AD (CD/21C0), stepped by ops A8 (CD/2829) and B1 (CD/20D8); the triangle fill reads it (CD/2173)
  BR_FX3D_ROTATED_X           = 0xCAFE,   // the rotation CD/3C8F's result X for the vertex in hand (CD/3CA2-3D8C); the projection adds FX3D_X (CD/284E)
  BR_FX3D_ROTATED_Y           = 0xCB00,   // the rotation CD/3C8F's result Y for the vertex in hand (CD/3CB9-3D65); the projection adds FX3D_Y (CD/2858)
  BR_FX3D_ROTATED_Z           = 0xCB02,   // the rotation CD/3C8F's Z for the vertex in hand: S(b,-x) + C(b,z) after the turn about y (CD/3CD6-3CEA), S(a,y) + C(a,it) after the turn about x (CD/3D27-3D3B); the turn about x reads it (CD/3CED)
  BR_FX3D_ROTATE_IN_X         = 0xCB06,   // the rotation CD/3C8F's input point X (word, read 8-bit): the vertex's radial X (CD/28AC), the model's byte 0 (CD/1EFE)
  BR_FX3D_ROTATE_IN_Y         = 0xCB08,   // the rotation CD/3C8F's input point Y (word, read 8-bit): the vertex's radial Y, angle + 40 (CD/28A3), the model's byte 1 (CD/1F06)
  BR_FX3D_ROTATE_IN_Z         = 0xCB0A,   // the rotation CD/3C8F's input point Z (word, read 8-bit): FX3D_Z (CD/28B3), the model's byte 2 + $51 (CD/1F0E)
  BR_FX_WINDOW_PAIR           = 0xCC64,   // the window pair (& 1) the triangle / quad fill draws into (CD/2173, CD/3925, D1/F9B0 set it; CD/3685, CD/38BD read it); CD/19A2 clears
  BR_FX_LINE_WAVE_PHASE       = 0xCC90,   // op 8F's line-wave phase: += b2 on the frames $7C & the rate mask is 0 (CD/2559, CD/25CA), the first index into CE:F48E; STZ by 80 04 (CD/2CF1)
  BR_FX_LINE_WAVE_LAYER       = 0xCC91,   // [2 * layer] the layers that take the line wave $0A00,X on their H scroll (word each: BG1, BG2, BG3): op 8F's b0 bits 5 / 6 / 7 (CD/2630-2648), read by the refill CD/082C; BG1's back to 0 in arena kind 1 (CD/2651); STZ CD/0EE9
  BR_PAD_LATCH                = 0xCC97,   // the pad latch (word): last frame's word first (CD/0345), then the keys newly pressed ~prev & held (CD/036E), the whole held word when the repeat runs out (CD/0381), 0 with nothing held (CD/0352); ORed into MENU_PAD (CD/0384)
  BR_PAD_HELD                 = 0xCC99,   // the decoded pad word $F8 of this frame (word): CD/0348 stores it after copying last frame's into $CC97; the repeat hands the whole of it to the latch (CD/0378)
  BR_PAD_REPEAT_DELAY         = 0xCC9B,   // the auto-repeat countdown (word): 0F with nothing held (CD/0352), DEC while a key stays held (CD/0373), 1 once it ran out (CD/0378), 18 after an A in the latch (CD/038E)
  BR_FX_OBJSHEET_QUADRANTS    = 0xCC9D,   // [0..3] the OBJ sheet's palette-quadrant word CF:E000[2 * sheet], stored twice (CD/1387): tile t takes the byte [(t & 18) >> 3] >> (t & 6), & 3 = the mask CD:1300[q] of its planes 2/3 (CD/1394-13A7, CD/13CA)
  BR_HUD_SIDE_BOOT            = 0xCCA1,   // the HUD strip's side at the boot, BAND_SIDE_REQ & 1, stored beside HUD_SIDE_WANTED and HUD_SIDE_INSTALLED (D1/F1DF-F1E9); never read
  BR_FX_PROGRAM_ID            = 0xCCA2,   // the loaded effect program's id, 0 none (CD/0EDE, CD/0F43; CD/0E9D tests 86 / 7B..7F; the teardown's 16-bit STX clears it with +1, CD/0497)
  BR_SHAKE_OFFSET             = 0xCCA4,   // [2 * pair] the shake's offsets the scroll refill adds (word each: BG1 X, BG1 Y, BG2 X, BG2 Y, BG3 X, BG3 Y): SHAKE_LAYER_MASK's bits hand them out (CD/0C19-0C45); an axis that is off zeroes its three (CD/0B56, CD/0BB9)
  BR_SHAKE_X_ON               = 0xCCB0,   // the shake's X axis is on (& 3), byte 0 of its record $CCB0..$CCB7 (D1/F73E, op C0 CD/1D98; CD/0B64 runs it; D1/F692 STZ)
  BR_SHAKE_Y_ON               = 0xCCB8,   // the shake's Y axis is on (& 3), byte 0 of its record $CCB8..$CCBF (D1/F749; CD/0BC7 runs it; D1/F692 STZ)
  BR_SHAKE_LAYER_MASK         = 0xCCC0,   // which layers take the shake's offsets: bits 7..2 = BG1 X, BG1 Y, BG2 X, BG2 Y, BG3 X, BG3 Y (D1:F6AC[x] | D1:F6B0[y], D1/F725; CD/0C19 applies)
  BR_PAL_STAGE_A_REC          = 0xCCC1,   // the staged palette-effect record A, 12 bytes (-> objslot record 8 at $0580; B follows at $CCCD and the NMI commits the two, x18, CD/0C69): +0 the mode byte 40, | 10 with $54 bit 6 (D1/F769); +1..+8 CE:F0E6[$53 & F0] (D1/F74D); +3 the step and +4/+5 the ticks from $54 & 38 (D1/F7A5, D1/F783); +6 $54 & 7 (D1/F779)
  BR_PAL_STAGE_A_ACC          = 0xCCC8,   // the staged palette record A's ($CCC1, -> record 8) byte +7, the fade's acc: $54 bit 7 normalises it to 00 / 80 (D1/F7C4, D1/F7EF), bit 6 swaps it with the limit (D1/F81D)
  BR_PAL_STAGE_A_LIMIT        = 0xCCC9,   // the staged palette record A's byte +8, the fade's limit (D1/F7CE, D1/F7F9; swapped with the acc D1/F81D-F828)
  BR_PAL_STAGE_B_REC          = 0xCCCD,   // the staged palette-effect record B, 12 bytes (-> objslot record 9 at $058C): +0 the mode byte as A's (D1/F769); +1..+8 CE:F0EE[$53 & F0] (D1/F74D); +3 the step, +4/+5 the ticks (the table's next entries, D1/F7A5, D1/F783); +6 $54 & 7 (D1/F779)
  BR_PAL_STAGE_B_ACC          = 0xCCD4,   // the staged palette record B's ($CCCD, -> record 9) byte +7, the fade's acc (D1/F7D8, D1/F803; swapped D1/F82B)
  BR_PAL_STAGE_B_LIMIT        = 0xCCD5,   // the staged palette record B's byte +8, the fade's limit (D1/F7E2, D1/F80D; swapped D1/F82B-F836)
  BR_PAL_STAGE_C_REC          = 0xCCD9,   // the staged palette-effect record the NMI commits to $0598 (objslot records 10 / 11, x12, PAL_RECORD_COMMIT bit 7, CD/0C4F): the death's fade CE:EFE1-EFE9 (CD/00AA), the arena's: +0 = $53 = CE:EFFA[$55] (CD/0E8F), +1..+8 the table's row (CD/0E69 / CD/0E81)
  BR_PAL_RECORD_COMMIT        = 0xCCE5,   // the staged palette-effect records the NMI commits (CD/0C48): bit 0 $CCC1 x18 -> $0580 (records 8 / 9; INC D1/F839), bit 7 $CCD9 x12 -> $0598 (records 10 / 11; CD/00B7, CD/0E94)
  BR_FX_PROGRAM_ENDED         = 0xCCEA,   // the effect program ran out: the runner's `STZ $5D9B / INC $CCEA` (CD/1650); CD/04B5 then takes it down (CD/0453, STZ CD/0497) and CD/0046 waits on it
  BR_MSG_DWELL_COUNT          = 0xCCEB,   // the message window's dwell left: loaded from CD/01A5's table by the message speed (CD/02BB), DEC a frame by the NMI while MSG_DWELL_ON and the window closes at 0 (D1/E7F1); STZ at the boot
  BR_MSG_WINDOW_PRESET        = 0xCCEC,   // 10 while the message window is up, else 0: an addend of the HDMA preset index (CD/028C, D0332 set + INC TILEMAP_UPLOAD_REQ; CD/01FD, D1/E7EC STZ; D1/FE5E, CD/064B read)
  BR_MSG_DWELL_ON             = 0xCCED,   // the message window's dwell runs: the NMI counts $CCEB down and closes the window (D1/E7EC); INC once the box is drawn (CD/04FC), STZ at a post (CD/025E) and at the close (CD/0200)
  BR_CGRAM_24_31_SAVED        = 0xCCEE,   // [0..15] the base page's CGRAM words 24-31 (BG3 palettes 6-7, $2030..$203F) saved at the boot (D1/F3E2); CD/0E23 puts them back on both pages ($2030 / $2230)
  BR_DEATH_COMBATANT          = 0xCD00,   // the combatant whose death CD/0043 runs (CD/0043 STA, from CF/FE76): its foot X pans the sound, $A08C,X its arena part (CD/0062); program op 80 0F clears its OBJ_PRIORITY (CD/2B5C)
  BR_DISSOLVE_STEP_SEL        = 0xCD01,   // which step the death's dissolve walks its tiles by: CE:EFEA[it & 7] is added to $CCFF a call (CD/0121-012F); 07 before the loop, its only writer (CD/00A0)
  BR_PAUSED                   = 0xCD02,   // the Start pause: toggled 0 / 1 by a Start press in the NMI (D1/E81E-E831, $CD03 the held latch); the NMI skips the scroll, $7C and the strip uploads (D1/E7DE, CD/08AF, CD/0902) and the main thread spins in CD/3E44 while set
  BR_PAUSE_KEY_LATCH          = 0xCD03,   // the Start key's held latch of the pause: 01 when a press toggles PAUSED (D1/E826 LDA / BNE, D1/E836), STZ while Start is up (D1/E83E) and by the auto-unpause (D1/E856); STZ at the boot
  BR_FX_COLRAMP_COUNT         = 0xCD04,   // the per-line COLDATA ramp's countdown: 1F at the effect load (CD/0F84), STZ by 80 00 (CD/2D4A), DEC a visit and the intensity = X - it (CD/2D51-2D59)
  BR_MSG_DRAW_STATE           = 0xCD05,   // the message window's draw runs while != 0: 01 at the post (D033A), then C2/0009's answer $0215 each frame, 10 drawing and 0 done (CD/04DF-04FC)
  BR_MSG_LAST_ID              = 0xCD06,   // the description box's dedup latch: the id last posted, FF none (D0316 `CMP $CD06 / BEQ`, D031B; D02E4)
  BR_FX_TEARDOWN_SHORT        = 0xCD07,   // non-zero: the effect's teardown takes its short path (CD/046E-0471 ->0497), as ARENA_KIND bit 7 does; only STZ at the boot (D1/F233)
  BR_FX_SEGMENT_ANGLE         = 0xCD08,   // the angle of a bound-point segment (CE/E7CF via CD/1B22, STA CD/1B3D; ops CC, D9): the quad arms turn the half-width $5D8E across it (CD/246A), op DA's triangle too (CD/1941)
  BR_FX_SHEETS_LOADED         = 0xCD0C,   // the sheets the effect load sent to VRAM: INC per sheet (CD/0FDD); non-zero at the exit runs the teardown CD/0453 (CD/03C1), which puts VRAM $5000 back and clears it (CD/0463); STZ D1/F242
  BR_FX_QUAD_X                = 0xCD0D,   // [4 * corner + pair] the quad's four corner Xs for the raster D1/F9AF (pair 1 at the odd address): the segment's ends +- the arms (CD/249F-24E4), the swaying beam (D1/EC30-EC4E)
  BR_FX_QUAD_Y                = 0xCD0F,   // [4 * corner + pair] the quad's four corner Ys for the raster D1/F9AF (pair 1 at the odd address) (CD/249F-24E4, D1/EC51)
  BR_NAME_BOX_UP              = 0xCD1D,   // an action-name box is up (INC CD/0295; 16-bit with +1): its close forgets $CE17 (D1/E7F6) and a description post is refused meanwhile (D0310)
  BR_FX_BLOCK_LAST_QUADRANT   = 0xCD1F,   // the quadrant index ($CA16 * 2) of the last BG3 block upload: the same quadrant and source skip the upload (CD/0624, STA CD/0636); FF at the effect load (CD/0F62)
  BR_FX_BLOCK_LAST_SRC        = 0xCD20,   // the source ($CA18, word) of the last BG3 block upload (CD/062C CPX, CD/0631 / CD/063C STX); FFFF at the effect load (CD/0F65)
  BR_SFX_STAGED               = 0xCD23,   // a staged sound waits ($CD24 the id, $CD25 the pan word): ops DC / E7 INC it (CD/1923, CD/18CF) and CD/3B5F posts it, cmd 18 (CD/04AF)
  BR_BATTLE_FLAGS_BOOT_COPY   = 0xCD27,   // the boot's copy of BATTLE_FLAGS $2989 (D1/F27F-F282): bit 5 (the demo) refuses the side toggle (CD/094C) and the Start pause (D1/E812)
  BR_FX_WOBBLE_STEP           = 0xCD28,   // op C4's anchor-wobble counter: INC every fourth frame ($7C & 3, CD/1C83-1C89), the wobble's four parameters (CD/1C8C); STZ at the effect load (CD/0EE1)
  BR_FX_FREEZE_REQ            = 0xCD29,   // the effect's freeze byte, program op DE's operand (CD/1918): the frame service copies it into $A028 after the runner (CD/09B2), which holds the OAM compose (CF/E764); STZ D1/F200
  BR_FX_OAM_CLEAR_OFF         = 0xCD2D,   // non-zero: the frame service skips the OAM clear JSL CE/F066 (CD/0989 LDA / BNE); program op E0's operand (CD/190F), STZ at the boot (D1/F203)
  BR_FX_LINE_WAIT_OFF         = 0xCD2E,   // non-zero: the frame service skips its line-64 wait before the runner (CD/099B LDA / BNE over CD/09AA); program op E2's operand (CD/1907), STZ D1/F21E
  BR_OBJSLOT_MODE_SAVED       = 0xCD2F,   // [record 0..7] the eight objslot records' mode bytes saved by the effect lock ($0520 + 12k, D1/F411) and put back when it drops (D1/F45F); 80 18 sets the first three to 30 (D1/E91A)
  BR_FX_SPLIT_SHIFT           = 0xCD37,   // op E7's split amount: += the operand, kept on FF, STZ first on another negative (CD/1888-1896); the upper records take it, the lower its negative (CD/1899..)
  BR_FX_BAND_HALF_HEIGHT      = 0xCD38,   // op E8's horizontal band, its half-height: += the operand (D1/FB72), the lines 6A - it .. 6A + it - 1 get the window; STZ at the effect load (CD/0EF2)
  BR_FX_BAND_LEFT             = 0xCD39,   // op E8's band, its W1 left edge (the right is its complement, D1/FB7B-FB82); op E9 adds its operand (D1/FB68)
  BR_FX_LINES_STEP            = 0xCD3A,   // how far a line effect has gone, kept between its frames: the line waves' amplitude is 60 - it (D1/EFED, D1/EEC4), the ramp's first line C0 - it (D1/EEA5), the opening window's half-width (D1/EDEA)
  BR_FX_LINES_STEP_2          = 0xCD3B,   // the second such count: the opening window's half-height (D1/EE50), the wave's place for op F3 (D1/EFD0), the next random line for 80 16 (CD/2AAF)
  BR_FX_REC_TIMEOUT           = 0xCD3C,   // op EF's timeout: INC a visit and at the wrap the objslot records 8-11 go off (CD/1834); STZ at the effect load (CD/0EE4) and the boot (D1/F25C)
  BR_BG_SWAP_RUNNING_ID       = 0xCD42,   // the era background the swap D1/ECF3 is loading, its A (STA D1/ECF6): the packets' row D1:ECDB[4 * it], the palette D1:ECCF[2 * it] (D1/ED69, D1/ED8A)
  BR_BG_SWAP_BUSY             = 0xCD43,   // the era background swap D1/ECF3 runs (INC at its head, STZ D1/EDC9): the main thread serves no other request meanwhile (CD/04CC)
  BR_BG_SWAP_REQ              = 0xCD44,   // a program asks for an era background: op F2 INC (CD/180F), served by the main thread's CD/04C7 (`JSL D1ECF3`, STZ CD/04D8); op F1 branches back while set (CD/1813)
  BR_BG_SWAP_ID               = 0xCD45,   // the era background asked for, op F2's operand (CD/180C); CD/04D1 hands it to D1/ECF3
  BR_FX_PPU_MASK              = 0xCD46,   // the AND mask program ops 93 / 9B / 9D / A0 apply to their CGADSUB / TM / TSW operand: FF (D1/F2A9), FD with $2A21 bit 0; op F5 sets it (CD/17FF)
  BR_LASTFORM_BG2_SCROLL_REC  = 0xCD47,   // [4 * record] the last form's own BG2 scroll records, 32 of them, which the preset gives BG2 in place of ARENA_BG2_SCROLL_REC (CE/EE9E): from CE:E08E a frame (CE/E18E)
  BR_LASTFORM_BG2_STEP        = 0xCDC7,   // the frame count that picks the records' place in CE:E08E, a step every four frames (CE/E1A6)
  BR_LASTFORM_BG2_STILL       = 0xCDC8,   // non-zero: the last form's BG2 records are 0, its background stands still (CE/E18E; 80 18 sets it, D1/E984)
  BR_LASTFORM_ROW_PHASE       = 0xCDC9,   // the 14-step cycle the last form's three palette rows rotate by: DEC a frame while $0524 is 0, 0D after 0 (CD/0AE3-0AEA, every fight); indexes D1:EA21 / EA2F / EA3D (D1/EB1A)
  BR_LASTFORM_FADE_COLOURS    = 0xCDCC,   // [2 * colour] the last form's 14 colours in fade (words): D0:FBE2[D1:E9EF[stage * 2]..] at a fade's start (D1/EB4C), each stepped a component toward the target stage's (D1/EA65); copied behind itself at $CDE8 for the rows' rotation (D1/EB06)
  BR_LASTFORM_FADE_COLOURS_AGAIN = 0xCDE8,   // the 14 colours of LASTFORM_FADE_COLOURS once more behind themselves, so a row rotated by up to 13 reads on past the end (D1/EB06)
  BR_LASTFORM_FADE_ON         = 0xCE0A,   // the last form's palette fade runs: INC when the stage wanted differs (D1/EB83), STZ when FADE_STEPS runs out (D1/EB03); the exit waits on it (CD/0DEB)
  BR_LASTFORM_STAGE_TARGET    = 0xCE0B,   // the last form's palette stage being faded to: 1-8 from its HP ($5FB0 against $5FB2 / 8) or STAGE_FORCE & 7F (D1/EB4C); D0:FBE2[D1:E9EF[2 * it]] (D1/EA65)
  BR_LASTFORM_STAGE           = 0xCE0C,   // the last form's palette stage on show, 08 at the boot (D1/F27A): steps one toward the HP's stage per fade, or jumps when forced (D1/EB4C)
  BR_LASTFORM_FADE_STEPS      = 0xCE0D,   // the last form's fade steps left: 20 at a fade's start (D1/EB88), DEC a pass (D1/EAFE)
  BR_LASTFORM_STAGE_FORCE     = 0xCE0E,   // bit 7 forces the last form's palette stage to & 7F (D1/EB4C); 80 at the exit (CD/0DC4), program op F7 (CD/17DF)
  BR_VRAM_POST_WIDE           = 0xCE0F,   // INC by program op 80 17 (D1/E987), STZ at the boot (D1/F26E): non-zero makes the chunked upload CD/3ED2 ship $1000 bytes a packet instead of $400 (CD/3EF8 LDA / BEQ) and the NMI skip the strip uploads for CD/09CE + CD/3EB4 (CD/088D `LDA $7ECE0F`)
  BR_FX_OP_F6_RELEASE         = 0xCE10,   // program op F6's flag: F6 branches back by its operand while it is 0 and then clears it (CD/17E5-17FB); 80 19 INCs it (CD/2AA1); D1/EBD0 picks the last form's row value ($45, or 0E minus it) on it; STZ at the boot (D1/F271)
  BR_SHEET_UPLOAD_BUSY        = 0xCE11,   // 1 inside the chunked upload CD/3ED2 (a packet a frame; STZ CD/3F9A): CD/04B5 holds the program's teardown and the background swap while it is set
  BR_EFFECT_LOCK_LATCH        = 0xCE12,   // the effect lock has saved the eight modes (D1/F431 once, INC D1/F436); D1/F457 puts them back and clears it when EFFECT_LOCK drops; program ops 80 17 / 18 INC it too
  BR_LASTFORM_FRAME_MASK      = 0xCE13,   // the frames the last form's palette machine D1/EA4B runs on: those with $7C & it == 0 (CD/097E-0983); 07 at the boot (D1/F2DA), 03 at the exit (CD/0DBF)
  BR_MSG_STRIP_HALF_PARITY    = 0xCE14,   // the NMI's counter (INC CD/0650, its only writer) whose bit 0 picks which half of the message strip this frame uploads ($5800 odd / $5980 even; CD/065F, CD/0694); never initialised: the field's leftover plus the fight's NMIs
  BR_PAUSE_LOCK               = 0xCE16,   // non-zero refuses the Start pause (D1/E819 LDA / BNE -> STZ PAUSED): FF from the boot (D1/F28A), 01 at the exit's band close (CD/0516), STZ when a band animation of mode < 80 runs out (CD/05F8)
  BR_NAME_BOX_ID              = 0xCE17,   // the action-name box's id on show, FF none: a post of the same id does nothing (CD/02A5 CMP / BEQ), = $CE18 once the box is drawn (CD/02C1); FF when its dwell closes it (D1/E7FD) and at the boot (D1/F28D)
  BR_NAME_BOX_ID_POSTED       = 0xCE18,   // the action-name box's id being posted (CD/02AA STA, after the CMP against NAME_BOX_ID); copied to NAME_BOX_ID once the box is drawn (CD/02BE)
  BR_EFFECT_LOCK              = 0xCFFF,   // the effect lock D1/F426 reads: set / cleared by script ops 2D / 2E (C1/58DE, C1/58E4) and program op E6 (CD/18C2); STZ at the boot (D1/F295)
  BR_FX_PAGES                 = 0xD000,   // [$200 * page] the effect's BG3 pages, 16 x 16 map words each: CD/1052 fills them with EE, CD/107D builds them from the effect's blocks; BLOCK_LAST_SRC points into them
  BR_FX_LINE_BASE             = 0xE500,   // [4 * entry] a line's own X base (word, 212 entries): -0010 a pass once its LINE_PICKS is set (80 16, CD/2AD3-2ADF), zeroed by 80 15 (CD/2AEF); op ED's first base, $E500,Y with Y += 8 (D1/EEC4)
  BR_FX_LINE_PICKS            = 0xE850,   // [4 * entry] the times 80 16 picked the line (word, = LINE_BASE + 0350): INC for C0:FE00[$CD3B++] * 4 (CD/2AAF-2ABF); non-zero lets the line's base drift (CD/2AD3)
};

#endif
