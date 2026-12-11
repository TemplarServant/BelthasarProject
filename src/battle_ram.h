// The battle's work-RAM bytes by name: offsets into the $7E plane (CtBattleHost.mem), as the ROM addresses them.
// Each name states what the notes in disasm/notes/battle_*.md derive for the byte; an address without one there
// keeps its number in the code.
#ifndef CT_BATTLE_RAM_H
#define CT_BATTLE_RAM_H

enum {
  BR_PARTY_CHAR_ID            = 0x2980,   // [seat] the party's character id; bit 7 = empty seat
  BR_BATTLE_FLAGS             = 0x2989,   // the battle's flags (bit 1 band layout, bit 5 demo, bit 7 no running away)
  BR_CONFIG_ATB               = 0x2990,   // Config: bit 6 ATB Active/Wait, & 7 the battle speed
  BR_CONFIG_CURSOR_MEMORY     = 0x2991,   // Config: bit 6 command cursor memory, bit 7 list cursor memory
  BR_ENEMY_STAGE_REC          = 0x29BF,   // [12 * slot] the enemies' staging records
  BR_CMD_RECORD               = 0x93EE,   // [7 * seat] a seat's command record; byte 0: 80 pending, 40 confirmed (C1/8562, C1/16EB)
  BR_CURRENT_CHOOSER          = 0x95D5,   // the seat choosing a command (the ready queue's head), FF none (C1/35A3)
  BR_MENU_SUBMODE             = 0x95DB,   // 0 command row / 1 Tech / 2 Item (C1/1C05)
  BR_ITEM_SCROLL              = 0x95E6,   // the item list's scroll
  BR_TARGET_SELECT_OPEN       = 0x9609,   // the target select is open (C1/12B6 INC, C1/157D DEC)
  BR_TARGET_GROUP             = 0x960D,   // the target group: bit 7 the PC-window stash, low bits the handler (07 = enemies)
  BR_TARGET_CURSOR            = 0x9614,   // the target cursor, an index into TARGET_CANDIDATES
  BR_CELL_LAYOUT              = 0x967C,   // [combatant] the cell-layout type (CC/EA70)
  BR_PRESENT                  = 0x96F5,   // [combatant] present flag (CC/E63D)
  BR_RANGE_VERDICT            = 0x9872,   // the range test's verdict: 0 within, FF beyond (C1/2B2B)
  BR_ANIM_SELECTOR            = 0x9877,   // the dispatched animation script's selector (C1/469A)
  BR_MENU_PASS_PHASE          = 0x9931,   // the phase counter behind MENU_PASS_REQ (CC/F0E6)
  BR_MENU_PASS_REQ            = 0x993A,   // the menu pass's request, raised by the frame service (CF/E745, C1/10E3)
  BR_TARGET_CANDIDATES        = 0x99C0,   // [0..10] the eligible targets, FF-padded (C1/27C5)
  BR_CONFIRM_FIFO             = 0x99D4,   // [0..3] the confirmed commands' actors, FF empty (C1/16D5, C1/8592)
  BR_CONFIRM_FIFO_DEPTH       = 0x99D8,   // the entries in CONFIRM_FIFO
  BR_ATB_WAIT_FREEZE          = 0x99E0,   // the Wait mode's live gate on the ATB (C1/1C08)
  BR_ATB_MODE                 = 0x99E1,   // ($2990 & 40) ^ 40: 0 Active, 40 Wait (CC/E387)
  BR_ATB_BAR_MAX              = 0x9F22,   // [seat] the gauge's maximum (the timer's last load)
  BR_HIDDEN                   = 0x9FF7,   // [combatant] hidden: bit 7 no body / untargetable (op 5E), else no cells (op 29)
  BR_ACTION_ACTIVE            = 0xA013,   // an action's window is open: the tick holds (C1/40A6 INC, C1/41B4 STZ)
  BR_CMD_CURSOR_MEMORY        = 0xA0D4,   // $2991 & 40 (CC/E39C)
  BR_LIST_CURSOR_MEMORY       = 0xA0D5,   // $2991 & 80 (CC/E39C)
  BR_FX_OBJ_X                 = 0xA240,   // [2 * slot] an effect object's screen X (word)
  BR_FX_OBJ_Y                 = 0xA250,   // [2 * slot] an effect object's screen Y (word)
  BR_BOOT_POSE                = 0xA4DC,   // [combatant] the staging record's pose, published at the boot (C1/34A7)
  BR_TARGET_HIGHLIGHT         = 0xA62D,   // [0..10] the highlighted / chosen targets (C1/2085)
  BR_READY_QUEUE              = 0xA6D9,   // [0..2] the PCs' ready queue: a seat or FF
  BR_READY_QUEUE_HEAD         = 0xA6DD,   // the ready queue's head cursor
  BR_RESOLVED_TARGET_COUNT    = 0xAD8D,   // the entries in RESOLVED_TARGETS
  BR_RESOLVED_TARGETS         = 0xAD8E,   // [0..10] the target resolver's list (C1/C1DD)
  BR_ATTACKER_HDR_FLAGS       = 0xAE4D,   // the attacker's staged header byte +7
  BR_ACTION_KIND              = 0xAE92,   // the action's kind: 1 physical, 2 tech, 3 item
  BR_ACTION_ID                = 0xAE93,   // the action's tech / item id
  BR_ENEMY_SLOT_COUNT         = 0xAEC6,   // the enemy slots staged (FD/B2C9)
  BR_TARGET_COUNT             = 0xAECB,   // the entries in TARGET_LIST
  BR_TARGET_LIST              = 0xAECC,   // [0..10] the action's victims, FF-terminated
  BR_ENEMY_TURN_OP            = 0xAEE3,   // the enemy turn's decoded op (C1/8D7E)
  BR_ROSTER_ID                = 0xAEFF,   // [combatant] the roster: a seat's character id or FF; the enemies from +3
  BR_ENEMY_ALIVE_ID           = 0xAF02,   // [slot] the enemy's id while alive, FF gone (= ROSTER_ID + 3)
  BR_ENEMY_ID                 = 0xAF0D,   // [slot] the staged enemy id
  BR_ENEMY_HIDDEN_FLAGS       = 0xAF15,   // [slot] bit 7 hidden at staging (FD/B2B1), bit 6 not offered as a target (FD/B8AF)
  BR_ACTION_NO_TARGET         = 0xAF23,   // the action was dropped for lack of a valid target (C1/AB72)
  BR_AI_COMMIT_STATE          = 0xAF24,   // the AI walk's state: 0 ends it, 1 after a commit (C1/975C)
  BR_ATB_TIMER                = 0xAFAB,   // [combatant] the ATB timer
  BR_ATB_FLAG                 = 0xB03A,   // [combatant] 0 stopped, 1 running, bit 7 ran out (C1/B947)
  BR_ATB_RELOAD               = 0xB158,   // [combatant] the ATB reload (FD/B807)
  BR_TURN_ORDER               = 0xB163,   // [0..10] the boot's combatant order (C1/808B)
  BR_CMD_PENDING              = 0xB188,   // [seat] the pending latch: CMD_RECORD's byte 0 while bit 7 (C1/8570-8585)
  BR_CURRENT_ACTOR            = 0xB18B,   // the acting combatant (C1/8597, C1/8D07)
  BR_HIT_RESULT               = 0xB200,   // 0 hit, 80 miss
  BR_AI_REEVAL_MARK           = 0xB242,   // [slot] FF: the slot's AI is evaluated again (C1/80D8)
  BR_AI_EVAL_SLOT             = 0xB252,   // the enemy slot the AI walk is on (C1/8C09)
  BR_AI_SECTION               = 0xB26B,   // [slot] the section the last evaluation chose, FF none (FD/B7DB)
  BR_CRIT_RNG_INDEX           = 0xB3E6,   // the critical hits' RNG stream index (C1/800F)
  BR_HUD_BAND_MODE            = 0xCA1E,   // the HUD band animator's mode: 0 still (CD/05B5)
  BR_TILEMAP_UPLOAD_REQ       = 0xCA24,   // the V-IRQ service's tilemap upload request (D1/FE5E)
};

#endif
