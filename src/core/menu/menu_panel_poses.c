// menu_panel_poses.c (menu_panel_poses.h).
#include "menu_panel_poses.h"
#include "menu.h"        // CtMenuSprRequest
#include "battle_ram.h"
#include "menu_ram.h"

// C2/AFED's panel loop, `B02B LDA $0D5D / BEQ / LDA #12 / B032 STA $1811,Y` (Y = C2/F626's block of the member,
// C2/8820's `LDA $0D5F,X`): the weak pose 12 when C2/A1EF set $0D5D (`LDA $0D38,X / CMP $9A93 / BCC`), else 00. Run
// by the Item overlay's build and C2/B34F's rebuild. menu2_item_rest.md.
void menuItemPanelPoses(const uint8_t* s7) {
  for (int k = 0; k < 3; k++) {
    const uint8_t v = s7[MR_ROSTER_CHAR + k];
    if (v & 0x80) break;
    const int pid = v & 7;
    const int hp = s7[BR_CHAR_SHEET + 3 + pid * 0x50] | (s7[BR_CHAR_SHEET + 4 + pid * 0x50] << 8);
    const int sc = s7[MR_HP_BAR_SCALE + pid * 2] | (s7[MR_HP_BAR_SCALE + 1 + pid * 2] << 8);
    CtMenuSprRequest(pid, sc >= hp ? 0x12 : 0);
  }
}

// C2/BEDC's panel loop (the Tech screen's target overlay), `BF11 LDA $0D38,X / CMP $9A93 / SEP #20 / LDA #00 / STA
// $1818,Y / BCC / LDA #12 / BF22 STA $1811,Y`: as C2/AFED's, except that X is still BEFE's `LDA $71 / ASL A / TAX` --
// the PANEL's index, not the member's. menu2_item_rest.md, "Source notes".
void menuTechPanelPoses(const uint8_t* s7) {
  for (int k = 0; k < 3; k++) {
    const uint8_t v = s7[MR_ROSTER_CHAR + k];
    if (v & 0x80) break;
    const int pid = v & 7;
    const int hp = s7[BR_CHAR_SHEET + 3 + pid * 0x50] | (s7[BR_CHAR_SHEET + 4 + pid * 0x50] << 8);
    const int sc = s7[MR_HP_BAR_SCALE + k * 2] | (s7[MR_HP_BAR_SCALE + 1 + k * 2] << 8);
    CtMenuSprRequest(pid, sc >= hp ? 0x12 : 0);
  }
}
