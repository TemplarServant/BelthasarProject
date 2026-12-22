// The $7F plane's bytes by name: offsets into bank $7F (CtBattleHost.glb, the field's glb: $7F:0000 on). The first
// $0200 bytes are the story-flag page the saves keep. Each name states what the ROM routine or the notes in
// disasm/notes/ derive for the byte; an address without one keeps its number in the code.
#ifndef CT_BANK7F_RAM_H
#define CT_BANK7F_RAM_H

enum {
  B7_MAGIC_LEARNED_CHARS      = 0x01E0,   // bit k: character k may learn magic; a tech whose record has bit 7 is learned only with it set (C1/F48A-F49E `AND $7F01E0`)
  B7_BATTLE_OUTCOME           = 0x01EC,   // the fight's outcome for the field: 0 a victory (C1/817A) or an escape (C1/81F8), 1 a defeat (C1/813F); the field's return reads it (C0/072E, C0/0289), the music's too (C0/1BF2), and the exit's last-form branch (CD/03F9)
  B7_BATTLE_KILLED_SLOTS      = 0x01EE,   // bit k: enemy slot k's death was on record at the fight's end (FD/AAB0-AACE from DEATH_LATCHED), the list the field keeps
  B7_TEXT_ARGS                = 0x0200,   // [0..] the text engine's arguments in bank $7F: the item id a treasure's message names (C0/1E69), a battle message's (C1/BC28)
  B7_FIELD_HDMA_TM            = 0x1520,   // the field HDMA table's TM byte, +1 its TS (channel 4, $212C: `64 $1520 70 $1520`; C0/25B6, C0/266B); the last death's CD/0079 writes PPU_STAGE_TM without BG1 there
};

#endif
