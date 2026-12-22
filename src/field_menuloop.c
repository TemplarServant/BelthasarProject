// field.c main()'s frame-loop blocks around the X menu (field_menuloop.h). Moved out of field.c unchanged
// (docs/ROADMAP.md D8).
#include "rom_verify.h"
#include "romview.h"     // the ROM's small tables in ct_assets.dat (CT_ASSET_TABLE)
#include "SDL.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include <limits.h>
#include <time.h>
#include <math.h>
#ifdef __APPLE__
#include "macos.h"
#endif
#include "scene.h"
#include "assets.h"
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "ct_cpu_infra.h"    // the oracle, linked in for CT_FIELDLOCK
#include "ct_lake_state.h"
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "settings.h"    // player options (ct_settings.ini)
#include "overlay.h"     // the F1 options overlay (a stub without third_party/imgui)
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#include "android.h"     // the device's data paths
#endif
#include "launcher.h"    // data folder and ROM screen (Windows, Linux)
#include "present.h"     // window and render backend
#include "motion.h"      // internal scale and frames between (mods)
#include "fieldnative.h" // frames between, drawn from the map layers and sprites
#include "widext.h"      // widescreen margins from ct_wide.dat (a mod)
#include "tileanim.h"    // FD/DE98, FD/E022: animated BG tiles
#ifdef CT_DATAFREE
#include "datapack.h"    // data-free build: the tables below come from the pack
#endif
#include "tables/ow_gullmap.h" // ROM tile -> captured gull atlas slot
#include "oam.h"            // CtActorScreenCoords
#include "menu.h"
#include "menu_cost.h"         // the menu open's NMI-off stretch, priced
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "seq_xlat.h"    // $C3 stages translated from the ROM
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/seq_racepic.c)
#include "seq_ending.h"   // the ending's $C3 stage (FF 2A/2B/2E/2F)
#include "seq_endingpic.h"   // its picture (entries 11, 14, 15)
#include "seq_entry3.h"   // entry 3 (FF 23, after the Blackbird)
#include "seq_entry4.h"   // entry 4 (FF 24, the Tyranno Lair: Lavos falls)
#include "debug_sections.h"
#include "seq_entry5pic.h"
#include "seq_entry5.h"   // entry 5 (C0/260E's A = 85: the vortex after Magus)
#include "seq_entry6.h"   // entry 6 (FF 26, the Epoch into Lavos's shell)
#include "seq_entry7.h"   // entry 7 (FF 07, the Day of Lavos after the lost final battle)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/battle_draw.c)
#include "scene_art.h"     // scene adjustments' art past a stage's edge (a mod)
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "collision.h"   // CtCollisionShapeSolid (C0/9AD3)
#include "player.h"      // CtPlayerControl, input -> velocity (C0/881E)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "world.h"       // the overworld engine
#include "ct_owobj.h"    // overworld object block layout (shared with world.c)
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "ct_owobj.h"        // (the placard is an overworld object)
#include "field_modes.h"
#include "field_treasure.h"
#include "field_window.h"
#include "field_sfx.h"
#include "field_caption.h"
#include "field_winrom.h"
#include "field_collide.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "field_menubuf.h"
#include "field_lock.h"
#include "field_main.h"
#include "field_menu.h"
#include "tables/ct_charbase.h"
#include "field_setup.h"
#define BTCHK(cond, ...) do { tot++; if (cond) ok++; else { printf("battletest: MISMATCH "); printf(__VA_ARGS__); printf("\n"); } } while (0)
#undef BTCHK
#include "field_menuloop.h"
#include "menu_ram.h"
#include "battle_ram.h"

// main()'s frame loop, the block under `if (getenv("CT_MENUSFX_COUNT"))`: moved out unchanged (D8).
void fieldMenuSfxCount(FieldMain* fm) {
  printf("menusfx-menu: phase=%d screen=%d opt=%d sub=%d itemrow=%d label=%d pick=%d\n",
         fm->menuPhase, fm->menuScreen, fm->menuOpt, fm->menuStatSub, fm->menuItemRow, fm->menuItemLabel, fm->menuItemPicked);
  // The two entry gates the ribbon can refuse on, and the module byte they are read against, so a
  // refused Save/Form can be told from a script that never got there.
  printf("menusfx-menu-gates: ow=%d loc=%04X $027C=%02X savept=%d saveCanOpen=%d formCanOpen=%d"
         " party=%02X%02X%02X lock=%02X formSlot=%d formPick=%d\n",
         fm->inWorld, fm->s7[MR_FIELD_LOCATION] | (fm->s7[MR_FIELD_LOCATION + 1] << 8), fm->s7[MR_WORLD_LOOP_STATE], (fm->glb[0x01CF] & 0x80) ? 1 : 0,
         CtMenuSaveCanOpen(fm->s7, fm->glb), CtMenuFormCanOpen(fm->s7, fm->glb),
         fm->s7[BR_PARTY_CHAR_ID], fm->s7[BR_PARTY_CHAR_ID + 1], fm->s7[BR_PARTY_CHAR_ID + 2], fm->glb[0x01DF], fm->menuFormSlot, fm->menuFormPick);
  // The Config screen's state (printed below as menucfg): the twelve working bytes $0D86..$0D91, the
  // three packed bytes $2990-92 (B writes them; they are in save record 0) and the button map $2993..$299B.
  // The Equip screen's state: the four equipped ids and the derived block the recompute wrote (C2/9137:
  // 7 stats +0x36..+0x3C, Atk +0x3D, Def +0x3E, the max-HP word +0x3F/+0x40), plus the candidate list.
  { const uint8_t* sh = fm->s7 + 0x2600 + (size_t)(fm->menuStatChar & 7) * 0x50;
    char cd[40]; int cn = fm->menuEqCount > 6 ? 6 : fm->menuEqCount;
    for (int q = 0; q < cn; q++) snprintf(cd + q * 2, 3, "%02X", fm->menuEqCand[q]);
    cd[cn * 2] = 0;
    printf("menuequip: char=%d sub=%d slot=%d gear=%02X/%02X/%02X/%02X stats=%02X%02X%02X%02X%02X%02X%02X"
           " atk=%02X def=%02X hp=%d cand=%d[%s] cell=%d\n",
           fm->menuStatChar, fm->menuStatSub, fm->menuEquipSlot, sh[0x29], sh[0x27], sh[0x28], sh[0x2A],
           sh[0x36], sh[0x37], sh[0x38], sh[0x39], sh[0x3A], sh[0x3B], sh[0x3C], sh[0x3D], sh[0x3E],
           sh[0x3F] | (sh[0x40] << 8), fm->menuEqCount, cd, fm->menuEqCell); }
  // The Tech screen's group walk: the tab ($7E:0418), the row/scroll, and the built list as id:mp pairs.
  { CtMenuHost th; memset(&th, 0, sizeof th); th.mem = fm->s7;
    { long rl3 = 0; th.rom = CtBattleRom(&rl3); th.romLen = rl3; }
    int ti[16], tm[16], tg[16], td[16];
    int tcid = fm->s7[BR_PARTY_CHAR_ID + fm->menuStatSlot] & 7;
    if (fm->menuStatSub == 1) tcid = fm->menuStatChar & 7;
    int tnn = CtMenuTechList(&th, tcid, fm->menuTechTab, ti, tm, tg, td, 16);
    char tb[128]; int tw = 0; tb[0] = 0;
    for (int q = 0; q < tnn && tw < 100; q++)
      tw += snprintf(tb + tw, sizeof tb - tw, "%s%02X:%d%s", q ? "," : "", ti[q], tm[q], td[q] ? "d" : "");
    char tdesc[40] = "";                           // ... and the bottom bar's own string, so the
    if (fm->menuStatSub == 1 && fm->menuTechRow < tnn)     // description table CC/3A09 is graded too
      CtMenuTechDesc(ti[fm->menuTechRow], tdesc, sizeof tdesc);
    printf("menutech: char=%d tab=%d row=%d scroll=%d n=%d [%s] desc=\"%s\"\n",
           tcid, fm->menuTechTab, fm->menuTechRow, fm->menuTechScroll, tnn, tb, tdesc); }
  // The party's live pools: what an Item use or a tech cast actually did.
  { char pl[96]; int pw = 0; pl[0] = 0;
    for (int q = 0; q < 3; q++) {
      int pid = fm->s7[BR_PARTY_CHAR_ID + q]; if (pid & 0x80) continue;
      const uint8_t* sh2 = fm->s7 + 0x2600 + (size_t)(pid & 7) * 0x50;
      pw += snprintf(pl + pw, sizeof pl - pw, "%s%d:%d/%d,%d/%d", pw ? " " : "", pid & 7,
                     sh2[3] | (sh2[4] << 8), sh2[0x3F] | (sh2[0x40] << 8),
                     sh2[7] | (sh2[8] << 8), sh2[9] | (sh2[10] << 8));
    }
    printf("menuparty: %s\n", pl); }
  { char w[40], k[24];
    for (int i = 0; i < 12; i++) snprintf(w + i * 2, 3, "%02X", fm->s7[MR_CFG_WORK + i]);
    for (int i = 0; i < 9; i++)  snprintf(k + i * 2, 3, "%02X", fm->s7[MR_BUTTON_MAP + i]);
    printf("menucfg: cell=%d sub=%d work=%s packed=%02X%02X%02X live=%s\n",
           fm->menuCfgCur, fm->menuCfgSub, w, fm->s7[BR_CONFIG_ATB], fm->s7[BR_CONFIG_CURSOR_MEMORY], fm->s7[BR_CONFIG_BATTLE_GAUGE], k); }
  printf("menusfx-menu-count: %d post(s) from %d event(s), %d silent\n",
         g_mnSfxPosts, g_mnSfxEvents, g_mnSfxSilent);
}

// main()'s frame loop, the block under `if (fm->walkScript)`: moved out unchanged (D8).
void fieldWalkScriptFrame(FieldMain* fm) {
  // The scan resumes at the token that held the last frame (a harness speed-up only: the same token is found as a
  // scan from the start finds it, and a frame number that goes back restarts it) -- a route of 3.4 M frames and
  // 10^5 tokens rescanned from its start every frame cost O(frames x tokens).
  static const char* wsCurBase = NULL; static const char* wsCurP = NULL; static int wsCurAt = 0;
  static unsigned wsCurPrevHm = 0;                     // the keys the token before the cached one held
  if (wsCurBase != fm->walkScript || fm->frameNo < wsCurAt) { wsCurBase = fm->walkScript; wsCurP = fm->walkScript; wsCurAt = 0; wsCurPrevHm = 0; }
  const char* p = wsCurP;
  int at = wsCurAt;
  unsigned prevHm = wsCurPrevHm;
  while (*p) {
    const char* tokP = p;
    char c = *p++;
    unsigned hm = 0;
    if (c == 'H') hm = (unsigned)strtoul(p, (char**)&p, 16);
    if (*p == ':') p++;
    int n = (int)strtol(p, (char**)&p, 10);
    if (fm->frameNo >= at && fm->frameNo < at + n) {
      wsCurP = tokP; wsCurAt = at; wsCurPrevHm = prevHm;
      if (c == 'H') {
        // A held key's edge is a key the token before did not hold, as the cartridge's pad reads it: the route's
        // `100:2,100:2` is A held four frames, one press (the --walkfile parser above, the same rule). MEASURED,
        // playthrough leg 17 (the queen's room): the second token's A was a second press in the port, which probed
        // obj 21 while the box was still closing (f2891) -- the cartridge activates it only on the next real A (f2931).
        unsigned nb = fm->frameNo == at ? (hm & ~prevHm) : 0;
        fm->wsMask = (uint16_t)hm;
        if (hm & 0x080) fm->wsDx = 1; else if (hm & 0x040) fm->wsDx = -1;
        if (hm & 0x020) fm->wsDy = 1; else if (hm & 0x010) fm->wsDy = -1;
        if (nb & 0x010) fm->upPressed = 1;   if (nb & 0x020) fm->downPressed = 1;
        if (nb & 0x040) fm->leftPressed = 1; if (nb & 0x080) fm->rightPressed = 1;
        if (hm & 0x100) { fm->wsAHeld = 1; if (nb & 0x100) fm->talkPressed = 1; }
        if (nb & 0x001) fm->wsB = 1;
        if (nb & 0x008) fm->wsStart = 1;
        if (nb & 0x200) fm->wsMenu = 1;
        break;
      }
      // u/d/l/r also raise the d-pad edge on the token's first frame, as 'a' raises A: a decision box's option
      // cursor reads `upPressed`/`downPressed` (the choice-cursor block below), while the direction itself is a
      // level (wsDy, held for the token's span). Movement is frozen while a choice box is up, so the level and
      // the edge never contend. Same variables the keys feed, no behaviour of its own, as b/s/m.
      if (c == 'u') { fm->wsDy = -1; if (fm->frameNo == at) fm->upPressed = 1; }
      else if (c == 'd') { fm->wsDy = 1; if (fm->frameNo == at) fm->downPressed = 1; }
      else if (c == 'l') { fm->wsDx = -1; if (fm->frameNo == at) fm->leftPressed = 1; }
      else if (c == 'r') { fm->wsDx = 1; if (fm->frameNo == at) fm->rightPressed = 1; }
      else if (c == 'z') { fm->wsDx = -1; fm->wsDy = 1; }   // diagonals (stairs): z=down-left,
      else if (c == 'x') { fm->wsDx = 1; fm->wsDy = 1; }    // x=down-right, q=up-left, e=up-right
      else if (c == 'q') { fm->wsDx = -1; fm->wsDy = -1; }
      else if (c == 'e') { fm->wsDx = 1; fm->wsDy = -1; }
      else if (c == 'a' && fm->frameNo == at) fm->talkPressed = 1;
      else if (c == 'A') { fm->wsAHeld = 1; if (fm->frameNo == at) fm->talkPressed = 1; }   // a pad's held A (the menu reads the level)
      else if (c == 'b' && fm->frameNo == at) fm->wsB = 1;        // B (name-entry backspace / menu cancel)
      else if (c == 's' && fm->frameNo == at) fm->wsStart = 1;    // Start (name-entry accept)
      else if (c == 'm' && fm->frameNo == at) fm->wsMenu = 1;     // X (open the menu)
      break;
    }
    at += n;
    prevHm = c == 'H' ? hm : 0;
    if (*p == ',') p++;
  }
}

// main()'s frame loop, the block under `if (fm->menuT >= 16)`: moved out unchanged (D8).
void fieldMenuOpenFrame(FieldMain* fm) {
  // C0/011B field-state save at black: $0102-4 lead tile/facing + the $7F1D09-26 block (see the mSave declaration).
  // Its head re-requests an open message box (`011B LDA $29 / BEQ ->0129 | LDA #01 / STA $29 | LDA #00 / STA $26 |
  // STZ $27`): after the menu C0/1F87 walks 1..5 again and C0/1FCD creates the window anew (the side re-resolved,
  // the string restarted: C0/1FF4 JSR C0/20F2 -> JSL C2/0003), so a re-requested box is laid out again from its
  // start.
  if (fm->f.vm && fm->s7[MR_FIELD_TEXTBOX_STATE]) { fm->s7[MR_FIELD_TEXTBOX_STATE] = 1; fm->s7[MR_FIELD_TEXTBOX_SIDE] = 0; fm->s7[MR_FIELD_TEXTBOX_HEIGHT] = 0; fm->tbLastIdx = -1; }
  fm->s7[MR_FIELD_LEAD_TILE_X] = (uint8_t)((int)fm->px >> 4); fm->s7[MR_FIELD_LEAD_TILE_Y] = (uint8_t)((int)fm->py >> 4); fm->s7[MR_FIELD_LEAD_FACING] = (uint8_t)fm->pfac;
  // C0/012C `LDY $97` / `LDA $1801,Y` / `$1881,Y` / `$1600,Y`: the three bytes come from the lead's slot, whose
  // position the port keeps in px/py (above). With no lead ($0197 = 0080, the sentinel: loc 0 under the load
  // shell) there is no position to keep: the ROM reads whatever sits at $1881 / $1901 / $1680, and so does this
  // (from power-on FF 00 00, so the New Game reboot goes to loc 000 tile (255, 0)).
  { int ly = fm->s7[BR_FIELD_PARTY_OBJ] | (fm->s7[BR_FIELD_PARTY_OBJ + 1] << 8);
    if (ly & 0x80) { fm->s7[MR_FIELD_LEAD_TILE_X] = fm->s7[(0x1801 + ly) & 0xFFFF]; fm->s7[MR_FIELD_LEAD_TILE_Y] = fm->s7[(0x1881 + ly) & 0xFFFF];
                     fm->s7[MR_FIELD_LEAD_FACING] = fm->s7[(0x1600 + ly) & 0xFFFF]; } }
  // C0/013D-01A4, the rest of the save, into the WRAM where C0/01A5's reload reads it back: each party slot's
  // ($0197,X >= 0) $1800 / $1880 and $0C00 words to $7F:1D09 / 1D0F / 1D15 + X, $01AB-$01AD to $7F:1D1B-1D1D,
  // $7F:3728 / 3748 / 3768 / 3781 to $7F:1D1E-1D25 and the window wave's $1DF9 to $7F:1D26 (C0/01FF puts it back).
  // C0/0918's MVN of $0920-$1DFF to $7F:2000 is not made: the port keeps the field's page live under the menu.
  for (int x = 0; x < 6; x += 2) {
    int sl = fm->s7[BR_FIELD_PARTY_OBJ + x];
    if (sl & 0x80) continue;                                     // C0/0142-0144 `LDA $97,X / BMI`
    for (int b = 0; b < 2; b++) {
      fm->s7[0x11D09 + x + b] = fm->s7[MR_FIELD_OBJ_X + sl + b]; fm->s7[0x11D0F + x + b] = fm->s7[MR_FIELD_OBJ_Y + sl + b];
      fm->s7[0x11D15 + x + b] = fm->s7[FV_OBJ_PRIO + sl + b];
    }
  }
  fm->s7[0x11D1B] = fm->s7[MR_FIELD_FOLLOW_RING_HEAD]; fm->s7[0x11D1C] = fm->s7[MR_FIELD_FOLLOW_RING_CURSOR]; fm->s7[0x11D1D] = fm->s7[MR_FIELD_FOLLOW_RING_CURSOR + 1];
  for (int b = 0; b < 2; b++) {
    fm->s7[0x11D1E + b] = fm->s7[0x13728 + b]; fm->s7[0x11D20 + b] = fm->s7[0x13748 + b];
    fm->s7[0x11D22 + b] = fm->s7[0x13768 + b]; fm->s7[0x11D24 + b] = fm->s7[0x13781 + b];
  }
  fm->s7[0x11D26] = fm->s7[MR_FIELD_WINDOW_WAVE_ON];
  mSave.px = fm->px; mSave.py = fm->py; mSave.pz = fm->pz; mSave.pfac = fm->pfac;   // camera lives in mem.s (VM frozen)
  // C0/013D-0164: `LDA $97,X / BMI / TAY`: slot k's object is the one the slot table $0197/$0199/$019B names, not
  // an object whose $1100 mode reads k (a scene's party ops rewrite the table before the menu opens), and an empty
  // slot (bit 7) writes nothing: its $7F:1D09 record keeps what the last save left. The records are the WRAM
  // image's, written above; the way out (C0/1A6F) reads them from there.
  mSave.valid = 1;
  // ROM $7E:0194-0196, the party shadow C0/1A1B compares against on the way out. Taken here,
  // with the rest of the C0/011B field-state save, so a Form exchange is detectable at close.
  mSave.party[0] = fm->s7[BR_PARTY_CHAR_ID]; mSave.party[1] = fm->s7[BR_PARTY_CHAR_ID + 1]; mSave.party[2] = fm->s7[BR_PARTY_CHAR_ID + 2];
  if (fm->inWorld) { fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); fieldLowKnown(0x1000, 0x1000, 0); mbOpen(0); }   // (the overworld's image is not the field's)
  else { fieldRingMenuOpen(fm->menuExchOn != 0, fm->menuLoaderOn != 0,     // C2/8096 -> C2/940D + records (and C2 works in $7E:3000-$669F)
                           MENU_RIBBON() && !fm->menuTest);   // (the ribbon's mode: mb*; not the --menutest tour)
         g_ringForeign = 0; fieldMapVouchForget(); }
  fm->menuPhase = 2; fm->menuT = 0; fm->prevBBtn = 1; fm->menuSprBuiltAtP = 0;   // require a fresh B press to close ($00F6 is an
                                                     // edge byte - a key held across the open must not
                                                     // instantly dismiss the screen)
  fm->prevLBtn = fm->prevRBtn = fm->prevABtn = 1;                // same edge guard for the ribbon L/R/A keys

  // $0407 is released by C2/8073 at C+15 (menuShellF == 15 below), the frame before the first menu NMI.
  fm->menuShellF = 0; fm->menuBri = 0; fm->menuRngCur = 0;   // C2/940D's fill zeroes $0D00 / $0D10
  // P = S0 + the screen's substate 0 (menu_shell_timing.md sec. 2.3): the ribbon's tab builder yields twice on tabs
  // 0/1/4/5 and once on 2/3 (C2/A0AC / A0BD). S0 = C + the boundaries the init's NMI-off stretch crosses
  // (menu_cost.h: C0/011B over the PC slots, the caller's arm, C2/8000's mode test, C2/D156 over the battery,
  // C2/816A over the roster): 16 with no save, 17 with one, 19 with three.
  { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int caller = fm->menuExchOn == 1 ? CT_MENU_CALLER_Y : fm->menuExchOn == 2 ? CT_MENU_CALLER_C8_00
               : (fm->menuNameOn || fm->menuShopOn || fm->menuSavePtOn) ? CT_MENU_CALLER_C8_HI
               : fm->menuLoaderOn ? CT_MENU_CALLER_C8_ODD : CT_MENU_CALLER_X;
    int mode = fm->menuExchOn ? 5 : fm->menuLoaderOn ? 0 : fm->menuNameOn ? 3 : fm->menuShopOn ? 2 : fm->menuSavePtOn ? 6 : 1;
    long st = ct_menu_open_stretch(rom, rl, fm->s7, fieldSram(), mode, caller);
    fm->menuShellS0 = st > 0 ? (int)(st / CT_FRAME_CPU_CYCLES) : 16;
    fm->menuShellS0 = costBiased("menu", fm->frameNo, fm->menuShellS0, 1);   // (CT_COSTBIAS: measurement only)
    if (getenv("CT_MENUSHELL")) printf("menushell: f%d C, NMI-off stretch %ld cycles = %.3f frames -> S0 = C+%d\n",
                                       fm->frameNo, st, st / (double)CT_FRAME_CPU_CYCLES, fm->menuShellS0); }
  fm->menuShellP = fm->menuShellS0 + (fm->menuShopOn ? 4 : ((fm->menuOpt == 2 || fm->menuOpt == 3) ? 1 : 2));
  // Under the rule (menuRuleNmiOnHold): the shop's substate 0, C2/D52B `JSR C2/DACA` / `INC $68 / JMP C2/83B2`,
  // has no yield (the 4 frames above were the one-frame valve rolling C2/DACA's CPU into real time), so the
  // fade-in task is spawned in S0's own frame. The ribbon's tab builder yields (C2/A0AC, A0BD) are the ROM's own
  // waits and do not move.
  if (fm->menuShopOn && menuRuleNmiOnHold()) fm->menuShellP = fm->menuShellS0;
  // Screen $07's substate 0 (C2/C7AC) reaches C2/C649 and C2/83B2 two scheduler scans after S0, and the song task
  // C2/CB8B spawns holds the CPU in its `JSL C7/0004`s, so with the song the two scans come after them (below).
  if (fm->menuExchOn) fm->menuShellP = fm->menuShellS0 + 2;
  // Screen $0B's substate 0 (C2/D4F8): C2/9AAD / C2/D065 / C2/D0E5, then C2/83B2 spawns the fade-in, two frames
  // after S0.
  if (fm->menuSavePtOn) fm->menuShellP = fm->menuShellS0 + 2;
  // Screen $0D's substate 0, C2/E1ED: $299F | $71 zero -> C2/E576 builds the selector and C2/83B2 spawns in the
  // same frame (P = S0); otherwise C2/E201 -> C2/E40E, CPU work the valve's logical oracle rolls into four frames
  // and the rule's into none (nameBuildFrames).
  if (fm->menuNameOn) fm->menuShellP = fm->menuShellS0 + (((fm->s7[MR_NAMING_DONE] | fm->menuNameId) & 0xFF) ? nameBuildFrames() : 0);
  // Screen $0E's substate 0, C2/E613: `JSR C2/E7C3` (the slot list), `INC $68 / JMP C2/83B2`: spawn = S0 + 1 on
  // the logical oracle without the rule (menu_shell_timing.md 2.3). (S0 above counts the battery's slot scan,
  // C2/D156.)
  if (fm->menuLoaderOn) fm->menuShellP = fm->menuShellS0 + 1;
  // Under the rule (menuRuleNmiOnHold): C2/E613 has no yield either (the + 1 was the valve rolling C2/E7C3's CPU
  // into real time), so the spawn is S0's.
  if (fm->menuLoaderOn && menuRuleNmiOnHold()) fm->menuShellP = fm->menuShellS0;
  // The mode-3 shell is up: C0/1958 -> C0/1960 JSL $C2:8000 -> C2/8064 -> C2/8068 JSR C2/8096, the five-command
  // prelude, the open's first sound. C2/8133 (the mode-1 open) unpacks the config $2990-92 into $0D86..$0D91 and
  // C2/C3B5 / C2/C43A lay the nav table at $7E:9380. menu_shell_timing.md.
  memcpy(fm->menuStash, fm->s7 + 0x0920, 0x14E0); fm->menuStashOw = 0;   // C0/011B, before C0/1960 `JSL $C2:8000`
  menuShellPrelude(fm->s7, fm->menuNameOn ? "naming" : fm->menuLoaderOn ? "loader" : "menu");   // C2/8068 JSR C2/8096
  // (the rest of the init -- C2/940D's fill, C2/8133 / C2/8139, the screen's substate 0 -- is the shell's, below)
}

// main()'s frame loop, the block under `if (fm->pendKind)`: moved out unchanged (D8).
void fieldPendingFrame(FieldMain* fm) {
  long lcDma = 0, lcCyc = 0; long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
  // Walked (field_cost.c): every leg of C0/0B5D -> C0/0B38 on the WRAM the load left, the object pass's ops as
  // the VM ran them (g_ctLzSpriteCycles, below) and C0/9DC3's arm (load9dc3). ct_lz_load_cost (the packets and a
  // measured first pass) stays only for a load the walk refuses (loadWalk.why: a leg it does not decide).
  int walked = 0;
  if (rimg && !fm->inWorld) {
    if (fm->loadWalkCyc >= 0) { lcCyc = fm->loadWalk.total + fm->load9dc3; walked = 1; }
    else lcCyc = ct_lz_load_cost(rimg, (size_t)rl, fm->pendDest, &lcDma, NULL);
  }
  // ...and the object pass's own decompressions, which no table can give: WHICH sprite sheets a location
  // loads depends on its objects' load ops and on C0/5C90's per-scene dedup, so the loaders count them as
  // they run (lz.h, g_ctLzSpriteCycles) and the window holds for them like the rest.
  if (!fm->inWorld) { fm->loadPostTotal = g_ctLzSpriteCycles; lcCyc += g_ctLzSpriteCycles; g_ctLzSpriteCycles = 0; }
  // Rounded up, as the ROM's arithmetic is: the window ends inside C0/286C at `JSR C0/EC60`, a wait for the next
  // vblank. Two kinds of time: lcCyc/lcDma are CPU and DMA work, of which a load frame hands 346888 cycles; the
  // JSLs are priced on the loader clock (wall time, 357368 a frame), so they must not be divided by the CPU share.
  // field_load_cost.md.
  const int fromReset = fm->coldResetCyc != 0;      // this load is the reset's C0:0066
  lcCyc += fm->coldResetCyc; fm->coldResetCyc = 0;     // a reset's C0/000E ran before this load (and in the same black): its DMA
  long lcWall = fm->coldResetWall; fm->coldResetWall = 0;   // ...and its JSL C7:0000
  const long owExitW = g_owExitWall; g_owExitWall = 0;   // ...or the world's exit before it (C2/246D -> C0/0B5D)
  if (!fm->inWorld) lcWall += owExitW;
  // ...and C0/1B8B's song JSL, inside the load: its whole-frame boundaries and the lines around them.
  { int sp = (!fm->inWorld && fm->f.vm) ? CtSceneLoadSongPrice() : -1;
    if (sp >= 0) lcWall += loadSinkWall(sp); }
  if (walked) {
    // The ROM's frames (CLAUDE.md, NMI-off loads): the stretch from C0/0B5A starts at phase 0, so its CPU work W
    // crosses floor(W / F) boundaries before C0/0B38's `LDA $4210 / BPL` (which waits a frame more past the
    // vblank's first 37 lines: ct_nmi_wait_frames), and C0/0B3F's NMI is followed by C0/EC60's wait: the first `INC
    // $19` is ct_nmi_wait_frames(W) + 1 frames after the commit = the port's loadHold + 2.
    long W = lcCyc + (long)((double)lcWall * (double)CT_LOAD_FRAME_CYCLES / 357368.0);
    fm->loadHold = ct_nmi_wait_frames(W) - 1;
    fm->loadW = W; fm->loadW0 = fm->loadHold;                // (the queued posts' SPC time joins W when they are flushed)
  } else {
    fm->loadW = 0;
    double lf = (double)(lcCyc + lcDma) / CT_LOAD_FRAME_CYCLES + (double)lcWall / 357368.0;
    fm->loadHold = (int)lf; if ((double)fm->loadHold < lf) fm->loadHold++;
  }
  // A load's window begins on the frame the load runs; a reset's on the reset's frame (C0/000E), and the port loads
  // one iteration after it, the window's second frame. The power-on's stretch starts on frame 0 and the port loads
  // in that same iteration: one frame more. field_load_cost.md.
  if (fm->powerOnLoad) fm->loadHold++;
  else if (fromReset && fm->loadHold > 0) fm->loadHold--;
  fm->powerOnLoad = 0;
  if (fm->inWorld && rimg) {                        // bank C2's loader (see above)
    int owN = 0;
    // Walked (ct_lz_world_load_cycles): the whole stretch from C0/0B5A to C2/23CC's `STA $4200`, priced over the
    // world's packets and the camera's cells ($E3/$E7 = the camera >> 3), from phase 0. C2/23CC turns the NMI on
    // (the same edge as the field's C0/0B38 poll), so the first world NMI is ct_nmi_wait_frames(W) frames after the
    // commit's and the port's black frames are one less. CT_OW_LOAD_REST stays only for a world the walk refuses.
    const char* owWhy = NULL;
    uint16_t e3[2] = { (uint16_t)(fm->wd.cam.bg1h >> 3), (uint16_t)(fm->wd.cam.bg2h >> 3) };
    uint16_t e7[2] = { (uint16_t)(fm->wd.cam.bg1v >> 3), (uint16_t)(fm->wd.cam.bg2v >> 3) };
    long owW = ct_lz_world_load_cycles(rimg, (size_t)rl, fm->haveWorld ? fm->wd.world : 0, e3, e7, &owN, &owWhy);
    if (owW >= 0) {
      { long bo = owBlackOmenCyc(&fm->wd);          // C2/2D91 (C2/2D6A), story D4 on 1F0 / 1F1 / 1F2 / 1F6
        if (bo && getenv("CT_LOADCOST")) printf("loadwalk: world %d -- C2/2D91 %ld cycles\n", fm->haveWorld ? fm->wd.world : 0, bo);
        owW += bo; }
      owW += (long)((double)owExitW * (double)CT_LOAD_FRAME_CYCLES / 357368.0);   // (a world left for another)
      lcCyc = owW;
      fm->loadHold = ct_nmi_wait_frames(owW) - 1;
      // ...and when C2/23CC lands inside that vblank the NMI is taken at once, before C2/23CF's `JSR C2/046E` reads
      // `$4B`: C2/0346 waits for the NEXT change, so the main loop's first look at `$1BEC` (C2/23EF) follows the
      // second NMI, and a request the first pass staged (the Epoch's `86`, C2/4387) is overwritten unposted by the
      // second pass's own (the world's song `10`, C2/18F9) -- the ROM's C2/0454 rule (owNmiOffFrames' *early).
      fm->owEntryEarly = ct_nmi_wait_frames(owW) == (int)(owW / 346886L);
      if (getenv("CT_LOADCOST")) printf("loadwalk: world NMI at C2/23CC %s (%ld into its frame)\n",
                                        fm->owEntryEarly ? "taken at once" : "at the next vblank", owW % 346886L);
      if (getenv("CT_LOADCOST")) printf("loadwalk: world %d -- %ld cycles, %d packet(s), cells %02X/%02X %02X/%02X\n",
                                        fm->haveWorld ? fm->wd.world : 0, owW, owN, e3[0], e7[0], e3[1], e7[1]);
    } else {
      if (getenv("CT_LOADCOST")) printf("loadwalk: world %d -- NOT WALKED: %s\n", fm->haveWorld ? fm->wd.world : 0, owWhy ? owWhy : "?");
      fm->owEntryEarly = 0;
      lcCyc = ct_lz_world_cost(rimg, (size_t)rl, fm->haveWorld ? fm->wd.world : 0, &owN) + CT_OW_LOAD_REST + owBlackOmenCyc(&fm->wd);
      fm->loadHold = (int)((lcCyc + CT_LOAD_FRAME_CYCLES - 1) / CT_LOAD_FRAME_CYCLES);
      // Under the rule (NMI-on work never costs frames) the window's last frame is not the load's: C2/23CC turns
      // the NMI on (`LDA #81 / STA $4200`) and waits (C2/23CF JSR C2/046E -> C2/0346), and the first NMI's object
      // pass builds the tilemap (C2/0A5A / C2/0A8D), NMI-on work the rule holds. CT_OW_LOAD_REST was measured
      // without the rule, so it carries that frame.
      if (fieldRuleNmiOnHold() && fm->loadHold > 0) fm->loadHold--;
    }
  }
  // ...and the port loads one iteration after the commit: C0/0C9A commits and then `LDX #06FF / TXS / BRL C0/0000`,
  // while the port learns the destination from the tick's poll. A walked load counts its frames from the commit; a
  // load the walk refuses, and the world, keep the one-iteration-late accounting, with the object/script load
  // (C0/0A14, 56D4, B192, 56A6, 28AA) unpriced: field_load_cost.md sections 7 and 9.

  fm->owEnterCd = 20; fm->pendKind = 0; fm->loadFadeF0 = fm->frameNo;
  { const uint8_t* lw = CtWramSys(fieldWram());   // 284B `BNE ->2866`, read once, here
    fm->loadRampSkip = (lw && lw[MR_FIELD_LOAD_RAMP_SKIP]) ? 1 : 0; }
  if (hostSyncFree()) fm->loadHold = 0;            // (the free mode: the load's black is the CPU's, not the game's)
  fm->loadHold = costBiased("load", fm->frameNo, fm->loadHold, 0);   // (CT_COSTBIAS: measurement only)
  if (fm->loadHold > 0) { fm->fade = 3; fm->fadeBri = 0; }
  else if (fm->inWorld) { fm->fade = 0; fm->fadeBri = 15; }  // the world lights itself (its fade object), see above
  else { fm->fade = 2; fm->fadeBri = 0; fm->loadFadeEntry = 1; fm->loadRamp = 1; }
  costSig(fm->inWorld ? "world" : "load", fm->frameNo, fm->inWorld ? (fm->haveWorld ? fm->wd.world : 0) : fm->scene);
  int opsN = 0;
  if ((fm->selftest || getenv("CT_LOADCOST")) && !fm->inWorld)
    printf("loadwalk: scene %d -- packets %ld anim %ld objects %ld party %ld pass %ld 9dc3 %ld vm %ld (ops %ld x%d)%s%s%s%s\n",
           fm->scene, fm->loadWalk.packets, fm->loadWalk.anim, fm->loadWalk.objects, fm->loadWalk.party, fm->loadWalk.pass, fm->load9dc3, fm->loadPostTotal,
           CtSceneLoadOpCycles(NULL), (CtSceneLoadOpCycles(&opsN), opsN),
           fm->loadWalk.why ? " -- NOT WALKED: " : "", fm->loadWalk.why ? fm->loadWalk.why : "",
           CtSceneLoadCostWhy() ? " -- op: " : "", CtSceneLoadCostWhy() ? CtSceneLoadCostWhy() : "");
  if (fm->selftest || getenv("CT_LOADCOST")) {
    if (lcWall) printf("loadcost: %s %d -- %ld cycles + %ld DMA + %ld on the loader clock = %d black frame(s) at f%d\n",
                       fm->inWorld ? "world" : "scene", fm->inWorld ? (fm->haveWorld ? fm->wd.world : -1) : fm->scene,
                       lcCyc, lcDma, lcWall, fm->loadHold, fm->frameNo);
    else printf("loadcost: %s %d -- %ld cycles + %ld DMA = %d black frame(s) at f%d\n",
                       fm->inWorld ? "world" : "scene", fm->inWorld ? (fm->haveWorld ? fm->wd.world : -1) : fm->scene,
                       lcCyc, lcDma, fm->loadHold, fm->frameNo); }
}

// main()'s frame loop, the block under `} else if (fm->menuPhase == 4)`: moved out unchanged (D8).
void fieldMenuCloseFrame(FieldMain* fm) {
  // C2/83CA's fade-out, one step a frame over the frozen image; the frame after it reaches 0 is the RTL (C2/82C1:
  // `$2100 = 80`, restore the stack, RTL): B .. B+6 = 13 .. 1, B+7 = 0, RTL at B+8 from a full 15 (sec. 3.1).
  if (fm->menuBri > 0) {
    fm->menuBri = (fm->menuBri - 2 < 0) ? 0 : fm->menuBri - 2;
    if (fm->menuLoaderOn) fm->ldrFadeF++;
    // Screen $07's close is C2/CC0E's own fade (C2/83CA), not C2/82B2's: no task is killed until the song is back,
    // so BG3's wave (FF/F716) and C2/F643's sprite blocks go on under the fade. menu2_form_screen.md.
    if (fm->menuExchOn && fm->menuExchMhOk) {
      CtMenuSprTick(&menuExchMh);
      CtMenuExchWaveNext(fm->menuExchWaveP >= 0 && !((fm->frameNo + 1 - fm->menuExchWaveP) & 1) &&
                         fm->menuExchSong != 2 && !fm->menuExchHold);
      CtMenuRenderExchange(&menuExchMh, fm->menuFrozen, !(fm->s7[MR_HAND_BLINK_MASK] & 1));
    }
    g_frameScreen = (CtFrameScreen){ .level = fm->menuBri, .levelOver = 15, .over = 0, .blankFrom = CAMH, .motLevel = fm->menuBri };   // (the frame's screen part)
    for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->menuFrozen[i] * g_frameScreen.level / 15);
  } else if (fm->menuExchOn && fm->menuExchSong == 1 && menuExchBusy()) {
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);            // C2/CC28 `LDA $2141 / BEQ` -- C2/CC2E JSR C2/821E: the driver
                                                       //   still answers the `81 08`
  } else if (fm->menuExchOn && fm->menuExchSong == 1) {
    // Screen $07's close, C2/CC23-CC4B after its C2/83CA: the song put back (`$2141` = 0, `11 <$0F0E> 80 80`
    // (C2/CBEB) and `81 10 xx xx` with xx = $04FB, or FF when it is 0 (C2/CBF7)) before C2/C802 JMP C2/82B2's RTL.
    // Their JSLs (the field song's upload) are frames of black before the RTL.
    int fr = 0;
    fm->s7[BR_SOUND_CMD] = 0x11; fm->s7[BR_SOUND_CMD + 1] = (uint8_t)fm->menuExchOld; fm->s7[BR_SOUND_CMD + 2] = 0x80; fm->s7[BR_SOUND_CMD + 3] = 0x80;
    fieldSoundFlush(fm->s7);
    if (g_fieldAudio) { int f1 = 0; CtAudioLastPostRaster(g_fieldAudio, &f1, NULL, NULL); fr += f1; }
    uint8_t v = fm->s7[0x04FB] ? fm->s7[0x04FB] : 0xFF;
    fm->s7[BR_SOUND_CMD] = 0x81; fm->s7[BR_SOUND_CMD + 1] = 0x10; fm->s7[BR_SOUND_CMD + 2] = v; fm->s7[BR_SOUND_CMD + 3] = v;
    fieldSoundFlush(fm->s7);
    if (g_fieldAudio) { int f2 = 0; CtAudioLastPostRaster(g_fieldAudio, &f2, NULL, NULL); fr += f2; }
    g_mnSfxPosts += 2; g_mnSfxEvents += 2; g_mnSfxSeen = 1;
    { static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
      fm->menuExchHold = ((ls || g_sndPaced || g_ruleAudio) && !hostSoundInstant()) ? fr : 0; }
    fm->menuExchSong = 2;
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
    if (getenv("CT_MENUSFX")) printf("menusfx-menu: exchange close 11 %02X, 81 10 %02X (C2/CC33) -- %d frame(s)\n",
                                     fm->menuExchOld, v, fr);
  } else if (fm->menuExchHold > 0) {
    fm->menuExchHold--;
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  } else if (fm->menuExchOn && fm->menuExchSong == 0 && !fm->menuExchTail) {
    // Screen $07's close with no song to put back ($0F0F = 0): C2/C7FF `JSR C2/CC0E / JMP C2/82B2`. C2/82B2 runs
    // C2/83CA again on $0D10 = 0 (C2/8403 -> C2/821E): one more NMI-on frame before C2/82C1's $2100 = 80 and the
    // RTL; the song path has the same wait. menu_shell_timing.md.
    fm->menuExchTail = 1;
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  } else {
    // ---- The RTL (R): back in the caller (C0/1964 X / C0/0D1C shop / C2/2556 overworld).
    long reloadS1 = -1; const char* reloadS1Why = NULL;    // the C0/0206 run's CPU time (CtSceneSlot1Cycles)
    if (fm->menuStashOw == 0) memcpy(fm->s7 + 0x0920, fm->menuStash, 0x14E0);          // C0/01A5 -> C0/0905
    else if (fm->menuStashOw == 1) { size_t o = 0; for (int k = 0; k < 6; k++) {  // C2/2E72
           memcpy(fm->s7 + kOwStash[k].at, fm->menuStash + o, kOwStash[k].len); o += kOwStash[k].len; }
           if (fm->haveWorld) worldReloadMenuScratch(&fm->assets, &fm->wd); }   // ...and C2/2C93's decompressions into WRAM
    fm->menuStashOw = -1;
    // Menu exit (C2/82B4 RTL -> field resume C0/1964-1984). The ROM re-runs the field load chain
    // (C0/01A5: VRAM rebuild + $7F2000 script re-decompress) because the menu overwrote them. The port
    // keeps the CtScene alive across the menu (destroying it would reset the event VM, which the ROM
    // does not do), so the exit restages what the chain rebuilds and reconciles the party (C0/1A03).
    if (mSave.valid && fm->f.vm) {                       // C0/011B restore -- field only (no scene out
      //                                                  on the overworld; mSave.valid is 0 there)
      // C0/01A5's rebuild legs before its C0/0206 (01C3 C0/0960, 01C6 C0/6DCF, 01C9 C0/7084, 01CF C0/A33B, 01D2
      // C0/09DD, 01D5 C0/0A14), ahead of the slot-1 run below. `01AA JSL FD/C2C1` right after C0/0905's restore;
      // `01CC JSR C0/7F7E` clears the whole $1D page (the wave's phase $1DFB with it); `01FF LDA $7F1D26 / STA
      // $1DF9` puts the wave's switch back. menu_shell_timing.md section 10.
      CtHdmaTableBuild(fm->s7);
      memset(fm->s7 + 0x1D00, 0, 0x100);
      fieldMapHeaderStage(CtSceneMem7E(fm->f.vm), fm->scene);
      // 01C3 C0/0960 -> C0/6D2F: the location's BG1/BG2 characters DMA'd to VRAM $2000 again, the animated
      // records' slots with them: until each record's next step (FD/E022) the picture shows the tileset's own
      // graphics there. menu_shell_timing.md section 10.
      if (fm->f.sd) { static uint8_t vb[0x6000];
        for (int i = 0; i < 0x3000; i++) { vb[2 * i] = (uint8_t)g_fieldVram[0x2000 + i]; vb[2 * i + 1] = (uint8_t)(g_fieldVram[0x2000 + i] >> 8); }
        if (CtFieldSceneTileDma(fm->f.sd, 0x2000, vb, 0x6000)) g_irqMapDirty = 1; }   // (the flag re-bakes the BG)
      { uint8_t m1, m2, m3; CtFieldSceneMapHeader(fm->f.sd, &m1, &m2, &m3);
        CtWramLayerScrollDecode(fm->s7, m1, m2, m3); }
      fieldMaskBounds7477(&fm->f, fm->s7);                     // A4FD -> C0/7477-74A5 (MEASURED, leg 55: $1D1A-1D1D by C0:74A5)
      fm->s7[MR_FIELD_WINDOW_WAVE_ON] = fm->s7[0x11D26];
      // Then C0/0206 `JSR C0/595C`: obj0's slot 1 run to its terminator over the fresh script, before the
      // reconcile (C0/1975 then C0/1978), the same trail the battle return (C0/0330) runs. A location whose
      // slot 1 re-posts its song or re-copies tiles does so here too.
      CtSceneRunObj0Slot1(fm->f.vm, "C0/0206");
      reloadS1 = CtSceneSlot1Cycles(&reloadS1Why);
      // The party reconcile, C0/1A03 (post-menu and post-battle). C0/1A1B compares $2980-82 with the shadow
      // $0194-0196 (the load's C0/0C34-0C44, refreshed by C0/1A5D-1A6D). Equal: only the positions go back.
      // Changed: every PC object is respawned (fn0, C0/597D) and the saved positions go by slot into the objects
      // $0197/$0199/$019B name now. menu2_shell_exit.md.
      int changed = (fm->s7[MR_FIELD_PARTY_SHADOW] != fm->s7[BR_PARTY_CHAR_ID] || fm->s7[MR_FIELD_PARTY_SHADOW + 1] != fm->s7[BR_PARTY_CHAR_ID + 1] || fm->s7[MR_FIELD_PARTY_SHADOW + 2] != fm->s7[BR_PARTY_CHAR_ID + 2]);
      if (changed) {
        int nre = CtSceneReconcileParty(fm->f.vm);                // C0/597D on every character's object
        fm->s7[MR_FIELD_PARTY_SHADOW] = fm->s7[BR_PARTY_CHAR_ID]; fm->s7[MR_FIELD_PARTY_SHADOW + 1] = fm->s7[BR_PARTY_CHAR_ID + 1]; fm->s7[MR_FIELD_PARTY_SHADOW + 2] = fm->s7[BR_PARTY_CHAR_ID + 2];   // C0/1A5D-1A6D
        if (getenv("CT_MENUSFX")) {
          int so[3];                                           // slot k's object in the table the respawns wrote
          for (int k = 0; k < 3; k++) {
            uint8_t sv = fm->s7[BR_FIELD_PARTY_OBJ + 2 * k];
            so[k] = (sv & 0x80 || sv / 2 >= CtSceneActorCount(fm->f.vm)) ? -1 : sv / 2;
          }
          printf("menureconcile: party %02X%02X%02X -> %02X%02X%02X, respawned %d, slots -> obj %d/%d/%d\n",
                 mSave.party[0], mSave.party[1], mSave.party[2],
                 fm->s7[BR_PARTY_CHAR_ID], fm->s7[BR_PARTY_CHAR_ID + 1], fm->s7[BR_PARTY_CHAR_ID + 2], nre, so[0], so[1], so[2]);
        }
      }
      // C0/1A6F-1A97, by slot X = 0, 2, 4: `LDA $97,X / BMI skip / TAY`, then the stashed WORDS go into the object
      // the table names now: $7F1D09,X -> $1800,Y, $7F1D0F,X -> $1880,Y, $7F1D15,X -> $0C00,Y (the sub-pixel
      // nibble with them). An object whose words still read the stash is left as it stands unless it has no
      // position of its own yet. menu2_shell_exit.md.
      for (int x = 0; x < 6; x += 2) {
        int sv = fm->s7[BR_FIELD_PARTY_OBJ + x];
        if (sv & 0x80) continue;                                              // C0/1A74-1A76
        int wx = fm->s7[0x11D09 + x] | (fm->s7[0x11D0A + x] << 8), wy = fm->s7[0x11D0F + x] | (fm->s7[0x11D10 + x] << 8);
        // The store is the object's position whatever it held: the VM's own takes the words unless it already
        // stands on them. (Leg 122's exchange, `C8 00` f85609-f107717: Ayla's object 6 is respawned for slot 2
        // with its VM position at 0000 FFFF while its page words, the restored stash's, already read 1780 19FF;
        // a test on the words alone left it there and the cartridge's Ayla was never drawn: 34 px of the end.)
        double vx = 0, vy = 0;
        int had = CtSceneLeadScriptPlaced(fm->f.vm, sv / 2, &vx, &vy)
                  && ((int)lround(vx * 16.0) & 0xFFFF) == wx && ((int)lround(vy * 16.0) & 0xFFFF) == wy;
        if (!had && sv / 2 < CtSceneActorCount(fm->f.vm))
          CtSceneSetActorPosF(fm->f.vm, sv / 2, (int16_t)wx / 16.0, (int16_t)wy / 16.0);
        fm->s7[MR_FIELD_OBJ_X + sv] = (uint8_t)wx; fm->s7[MR_FIELD_OBJ_X + 1 + sv] = (uint8_t)(wx >> 8);    // C0/1A7B-1A7F
        fm->s7[MR_FIELD_OBJ_Y + sv] = (uint8_t)wy; fm->s7[MR_FIELD_OBJ_Y + 1 + sv] = (uint8_t)(wy >> 8);    // C0/1A82-1A86
        fm->s7[FV_OBJ_PRIO + sv] = fm->s7[0x11D15 + x]; fm->s7[FV_OBJ_PRIO + 1 + sv] = fm->s7[0x11D16 + x];   // C0/1A89-1A8D
        if (getenv("CT_MENUSFX")) {                    // what the object holds now (the VM's own position)
          double ox = -1, oy = -1;
          CtSceneLeadScriptPlaced(fm->f.vm, sv / 2, &ox, &oy);
          printf("menureconcile: slot %d obj %d at %04X %04X (stash %04X %04X%s) prio %02X%02X\n", x / 2, sv / 2,
                 (int)(ox * 16.0) & 0xFFFF, (int)(oy * 16.0) & 0xFFFF, wx, wy, had ? "" : ", moved",
                 fm->s7[FV_OBJ_PRIO + 1 + sv], fm->s7[FV_OBJ_PRIO + sv]);
        }
      }
      // C0/1A99-1AA9, the changed party's tail (C0/1A1B returns before it when the party is the shadow's): the
      // follower ring's cursors come back from the open's stash, `LDA $7F1D1B / STA $AB`, `$7F1D1C -> $AC`,
      // `$7F1D1D -> $AD`. The respawns' follower arm (C0/4356 `STZ $AB/$AC/$AD`) had zeroed them, and C0/A27D
      // moves a follower by the gap between two of them.
      if (changed) { fm->s7[MR_FIELD_FOLLOW_RING_HEAD] = fm->s7[0x11D1B]; fm->s7[MR_FIELD_FOLLOW_RING_CURSOR] = fm->s7[0x11D1C]; fm->s7[MR_FIELD_FOLLOW_RING_CURSOR + 1] = fm->s7[0x11D1D]; }
      // Then C0/B192 (`197B` / `19F9` / the shop's `0D30`, each right before its C0/2824): every object's staging
      // counter $1B00,X := 0 (count $7F2000, 8-bit count and index) and `BRL C0/E935` (the arena owners $0BC0-0BC7
      // := 80). The sweep below (C0/B0E6) zeroes only an object it admits. menu2_shell_exit.md.
      { uint8_t a = fm->s7[0x12000], y = 0;
        do { fm->s7[MR_FIELD_OBJ_STAGED_PASSES + y] = 0; y = (uint8_t)(y + 2); } while (--a);
        memset(fm->s7 + 0x0BC0, 0x80, 8); }
      fm->px = mSave.px; fm->py = mSave.py; fm->pz = mSave.pz; fm->pfac = mSave.pfac;
      // C0/2824 -> C0/286C's first JSR, C0/28E1: the map came back from C0/A33B with every door closed, and the
      // list (C0/01A5 does not run C0/28AA) opens again each one opened before the menu. (The render's copy of
      // the map was never closed, since the reload does not rebuild it, so this is the WRAM.)
      fieldDoorListApply("reload", fm->frameNo);
      fieldChestPrebumpWram(CtWramSys(fieldWram()), CtWramGlb(fieldWram()), fm->scene, fm->f.C.cw, fm->f.C.ch);   // 0A50 -> A712
      // ...and C0/286C's next leg, `286F JSR C0/0A50`: the camera from the saved arrival tile (C0/74A6 -> C0/7506 /
      // C0/7553 on $0102/$0103, not the camera the menu found: a scripted scroll does not survive the menu), C0/74AC's
      // window over the scroll C0/A33B decoded above, and the tilemaps built for that camera (C0/0A73) -- the
      // location load's entry, the $1D page being as fresh as after one.
      CtSceneLoadCameraEntry(fm->f.vm, fm->s7[MR_FIELD_LEAD_TILE_X], fm->s7[MR_FIELD_LEAD_TILE_Y]);
      fieldEntryTilemapFill(&fm->f, fm->scene);
      fieldPassObjSlots();                         // C0/2872 JSR C0/6F79
      CtSceneMenuReloadObjects(fm->f.vm);              // C0/2875-2881: 7155 / E935 / B204 / A7E9 / B0E6 (the list rebuilt)
      fieldPaletteText(CtWramSys(fieldWram()));    // C0/2887 JSR C0/70E9 (the reload's C0/01C9 was the rows)
    }
    if (fm->menuTest && fm->f.vm) {                            // resume-instant fidelity vs the press instant
      mtSnapshot(fm->f.vm, fm->px, fm->py, fm->pz, fm->pfac, &fm->mtPost);
      fm->mtResumeOk = (memcmp(&fm->mtPre, &fm->mtPost, sizeof fm->mtPre) == 0);
    }
    if (fm->inWorld) {
      // The overworld's return (C2/2556 -> C2/2E72 -> C2/03EF -> C2/2C93 -> C2/2566, menu_shell_timing.md 3.3),
      // NMI off: C2/2E72's MVNs (0x60F8 bytes at 46 master cycles), C2/2C93's rebuild (ct_lz_world_return_cost)
      // and the measured remainder CT_OW_RETURN_REST (derived like CT_OW_LOAD_REST); then C2/2566's fade-in
      // object.
      #define CT_OW_RETURN_REST 964078L
      long rl = 0, cyc = 0; const uint8_t* rimg = CtBattleRom(&rl);
      for (int k = 0; k < 6; k++) cyc += (long)kOwStash[k].len * 46;
      if (rimg) cyc += ct_lz_world_return_cost(rimg, (size_t)rl, fm->haveWorld ? fm->wd.world : 0, NULL);
      cyc += CT_OW_RETURN_REST;
      fm->menuReloadW = (int)((cyc + CT_LOAD_FRAME_CYCLES - 1) / CT_LOAD_FRAME_CYCLES);
      fm->menuReloadT = 0; fm->menuPhase = 5; fm->menuT = 0;
      if (getenv("CT_MENUSHELL")) printf("menushell: f%d RTL world, return %ld cycles = %d frame(s)\n",
                                         fm->frameNo, cyc, fm->menuReloadW);
    }
    else {
      // The field's reload (C0/01A5 .. C0/286C, menu_shell_timing.md section 10): one NMI-off stretch from C0/0B5D
      // to C0/0B28's vblank wait C0/0B38, priced over the state just restored (field_cost.c). W = floor(C / F)
      // black frames follow the RTL's, + 1 by ct_nmi_wait_frames. Not ported: a leg the walk does not cover falls
      // back to the location-load estimate and says so.
      long rl = 0; const uint8_t* rimg = CtBattleRom(&rl);
      int loc = (fm->s7[MR_FIELD_LOCATION] | (fm->s7[MR_FIELD_LOCATION + 1] << 8)) & 0x1FF;
      CtReloadCost rc; memset(&rc, 0, sizeof rc);
      long cyc = rimg ? ct_field_reload_cycles_slot1(rimg, rl, fm->s7, loc, (fm->menuShopOn || fm->menuNameOn || fm->menuSavePtOn)
                                                     ? CT_RELOAD_CALLER_C8 : CT_RELOAD_CALLER_X,
                                                     reloadS1, reloadS1Why, &rc) : -1;   // slot 1: the VM's run
      if (cyc > 0) fm->menuReloadW = costBiased("reload", fm->frameNo, ct_nmi_wait_frames(cyc), 1);   // C0/0B38's wait: + 1 only past the vblank's 37 lines
      else {
        long dma = 0, lc = rimg ? ct_lz_load_cost(rimg, (size_t)rl, loc, &dma, NULL) : 0;
        double lf = (double)(lc + 190L * 1364 + dma) / CT_LOAD_FRAME_CYCLES;
        fm->menuReloadW = (int)lf; if ((double)fm->menuReloadW < lf) fm->menuReloadW++;
      }
      fm->menuReloadT = 0; fm->menuPhase = 5; fm->menuT = 0;
      if (getenv("CT_MENUSHELL"))
        printf("menushell: f%d RTL loc %03X, reload %ld cycles (pre %ld, pass %ld, %d drawn) = %d frame(s)%s%s\n",
               fm->frameNo, loc, cyc, rc.pre, rc.pass, rc.objects, fm->menuReloadW,
               rc.why ? " -- NOT WALKED, the load estimate: " : "", rc.why ? rc.why : "");
    }
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  }
  if (fm->menuPhase == 4) fm->s7[MR_INIDISP_SHADOW] = (uint8_t)fm->menuBri;  // C2/83F5 / C2/83E5 (the RTL frame leaves it to C0/0905)
}

// main()'s frame loop, the block under `} else if (fm->menuPhase == 2 && fm->menuShellF <= fm->menuShellP)`: moved out unchanged (D8).
void fieldMenuFrame(FieldMain* fm) {
  // The init chain's RAM in its own order (menu_shell_timing.md section 2.2): C2/940D's fill zeroes $0C00-1DFF on
  // C+1 (both callers put their block back at the RTL, menuStash) and the direct page (C2/9503), which nothing
  // puts back for the field; C2/8133 and C2/8139 -> C2/9875 at C+15; the shop's C2/D52B -> C2/DACA at S0.
  if (fm->menuShellF == fm->menuShellP) fm->menuFadeLive = 1;   // C2/83B2: the fade-in task, spawned at P
  if (fm->menuShellF == 1) { memset(fm->s7 + 0x0C00, 0, 0x1200); fm->menuSbTask = 0;   // (C2/82B6's FF kill: no task survives)
                         memset(fm->s7, 0, 0x00F0);              // C2/9503: the direct page (see above)
                         fm->menuWinDim = -1; }                  // (the fill's $2E00-FFFF: the CGRAM shadow too)
  if (fm->menuShellF == fm->menuShellS0 - 1) {
    fm->menuWinColour = fm->s7[BR_CONFIG_CURSOR_MEMORY] & 7;                  // C2/983F: $0D8C = $2991 & 7 / JMP C2/C511
    CtMenuRosterLists(fm->s7);                           // C2/8115 + C2/8130 JSR C2/816A (+ FF/F813's $85)
    CtMenuConfigUnpack(fm->s7); CtMenuConfigBuild(fm->s7);   // C2/8133 (+ the screen build's nav table, C2/C3B5)
    CtMenuOpenFlags(fm->s7, fm->glb);                        // C2/9875's head: $0D32 / $0D34 / $0D36
    CtMenuOpenSheets(fm->s7);                            // C2/8139 -> C2/9875: the bag cleanup + the seven sheets
    CtMenuItemOpenGate(fm->s7, fm->glb);                     // ... and C2/9969: the Shelter's bit on a save point only
  }
  // The ribbon's substate 0 (C2/99EA, C2/9A10 JSR C2/9AAD, C2/9A13 JSR C2/9B54) at S0; the tab builder's tail at P.
  if (fm->menuScreen == 0 && fm->menuShellF == fm->menuShellS0) menuRibbonMembers(fm);
  if (g_mbOn && fm->menuScreen == 0 && fm->menuShellF == fm->menuShellS0) { mbMarble(); mbTabStart(fm->s7, fm->menuOpt); }
  if (g_mbOn && fm->menuScreen == 0 && fm->menuShellF == fm->menuShellP) mbTabEnd(fm->s7, fm->menuOpt);
  if (fm->menuNameOn && fm->menuShellF == fm->menuShellS0 - 1) fm->s7[0x0071] = (uint8_t)fm->menuNameId;   // C2/806B LDA $0A01 / STA $71
  if (fm->menuExchOn && fm->menuShellF == fm->menuShellS0 - 1) fm->s7[MR_SCREEN_ID] = 0x07;   // C2/807F, C2/808F[5] (C+15)
  if (fm->menuLoaderOn && fm->menuShellF == fm->menuShellS0) {                  // S0: C2/E613 -> C2/E7C3 (C2/E7CF: the cursor on
    CtMenuHost lh; fieldLoaderHost(&lh);                   //   $30:7FE0's slot, else New Game)
    fm->ldrCur = CtMenuLoaderDefaultRow(&lh);
    if (fm->selftest) printf("loader: screen $0E open, %d slot(s), cursor row %d\n",
                         CtMenuLoaderOccupancy(&lh, NULL), fm->ldrCur);
  }
  if (fm->menuNameOn && fm->menuShellF == fm->menuShellS0 && fm->menuName68 == 0) {   // S0: C2/E1ED, the router
    fm->s7[MR_NAMING_DONE] |= fm->s7[0x0071];                          // 2E1ED LDA $299F / ORA $71 / STA $299F / BNE
    if (!fm->s7[MR_NAMING_DONE]) {                                 // 2E1F7 JSR C2/E576: the selector (the ROM's MVNs, C2/ED31
      fm->s7[MR_BG3_VOFS] = 1; fm->s7[MR_BG3_VOFS + 1] = 0;                  //   $FF:C429, C2/86DD -- CtMenuRenderAtbSel draws them),
      fm->s7[MR_HDMAEN_SHADOW] = 5;                                  //   $0D0E = 1, $0D13 = 5; $54 is the fill's 0 (ACTIVE)
      fm->atbSelRow = 0; fm->atbTypeStep = 1 << 20;            //   and $0D77 too, so the first call types (C2/E5D3)
      CtMenuAtbSelOpen();                                  //   (the typewriter's RAM as C2/9819's fill leaves it)
      fm->menuName68 = 2;                                  // 2E1FA LDA #02 / STA $68 / JMP C2/83B2
    }
  }
  if (fm->menuNameOn && fm->menuShellF == fm->menuShellP && (fm->menuName68 == 0 || fm->menuName68 == 3)) {
    // C2/E201 -> C2/E40E's RAM when the build returns: the record prefilled into $0F00 (C2/E47B-E49A), $0F06 = 0,
    // the grid cursor $0F08/09, the prompt's gate C2/E528 on $299F and C2/E534's $0D13 / $299F; then C2/E204 `INC
    // $68` and C2/83B2's fade-in spawn (P). naming_screen_sfx.md.
    memcpy(fm->nmCt, fm->s7 + 0x2C23 + fm->menuNameId * 6, 6);
    for (int i = 0; i < 5; i++) fm->nmBuf[i] = ctToAscii(fm->nmCt[i]);
    fm->nmBuf[5] = 0; fm->nmPos = 0; fm->nmRow = 0; fm->nmCol = 0;
    int prompt = !(fm->s7[MR_NAMING_DONE] | fm->s7[0x29A0]);
    if (prompt) fm->s7[MR_SCROLLBAR_HIDE]--;
    fm->s7[MR_HDMAEN_SHADOW] = prompt ? 0x7F : 0x1D; fm->s7[MR_NAMING_DONE] = fm->s7[MR_HDMAEN_SHADOW];
    fm->nmMsgShow = prompt;
    fm->menuName68++;
  }
  if (fm->menuScreen <= 6 && ((fm->menuShellF == fm->menuShellP && fm->menuOpt == 0) || (fm->menuShellF == fm->menuShellS0 && fm->menuOpt == 4)))
    fm->menuWinDim = fm->menuWinColour;                      // C2/A0E7: the Equip tab's C2/A0E2 / the Form tab's C2/CA27
  if (fm->menuShellF == fm->menuShellS0 && fm->menuShopOn) {              // S0: C2/D52B -> C2/DACA, the shop's own build
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    int shopNo = CtSceneShop(fm->f.vm) & 0x3F;
    { const char* fsn = getenv("CT_SHOPNO"); if (fsn) shopNo = (int)strtol(fsn, NULL, 16) & 0x3F; }   // test only
    CtMenuShopOpen(&menuShop, fm->s7, fm->glb, rom, rl, shopNo);
    fm->menuWinDim = fm->menuWinColour;                      // C2/DB46 JSR C2/A0E7
    fm->s7[MR_SPRITE_ADVANCE_BUDGET] = 7;                                  // C2/DC26 LDA #07 / STA $0D75 (the build's sprite budget)
    if (getenv("CT_SHOPTRACE")) printf("shop: f%d built shop %02X: %d item(s) at S0 (C2/DACA); substate 1 at P+1\n",
                                       fm->frameNo, menuShop.shopNo, menuShop.nList);
  }
  // Screen $07's substate 0 (C2/C7AC): `$0D36 = $0D37 = $71` (0: C0/19C7's X), C2/CB8B (the song task) and the
  // roster C2/CD2B, at S0. C2/CB8B: unless $7F01CF bit 6, the song playing ($02AE, or $29AE when $0D32) goes to
  // $0F0E and, if it is not $3E already, $0F0F = 1 and a task (C2/CBBF: `$2141` = 0, then C2/CBEB `14 3E 80 80`,
  // C2/CBF7 `81 01 FF FF`, then `$2143 & 0F` != 0, C2/8216) whose JSLs and wait are the frames C2/C649 waits for.
  if (fm->menuShellF == fm->menuShellS0 && fm->menuExchOn) {
    long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
    fm->s7[0x0071] = 0; fm->s7[MR_FORM_RESERVE_OFF] = fm->s7[0x0071]; fm->s7[MR_FORM_RESERVE_OFF + 1] = fm->s7[0x0071];   // C2/C7AC-C7B3
    CtMenuExchRoster(fm->s7, fm->glb);                         // C2/CD2B
    CtMenuExchGraph(fm->s7, rom, rl);                      // the setup list's $FF:B77A -> $9380
    CtMenuExchPrompt(fm->s7, rom, rl);                     // C2/C9E5's C2/F905 + C2/FBB4: the prompt's text (at S0)
    fm->menuWinDim = fm->menuWinColour;
    fm->menuExchSong = 0; fm->s7[MR_FORM_SONG_SWAPPED] = 0;                  // C2/CB8B STZ $0F0F
    if (!(fm->glb[0x01CF] & 0x40)) {                       // C2/CB8E-CB94
      uint8_t cur = fm->s7[MR_OPENED_ON_FIELD_MAP] ? fm->s7[MR_FIELD_SONG_ID] : fm->s7[MR_WORLD_SONG_PLAYING];   // C2/CB96-CBA1
      fm->s7[MR_FORM_SONG_BEFORE] = cur; fm->menuExchOld = cur;
      if (cur != 0x3E) {                               // C2/CBA4-CBA8: C2/CBBF's task, posted below
        fm->s7[MR_FORM_SONG_SWAPPED] = 1; fm->menuExchSong = 3;
        // C2/CBAB `LDX #0108 / STX $02 / JSR C2/CBF7`: `81 08 01 01`, the room's song down, posted here -- before the
        // task C2/CBBF is spawned (C2/CBB5) and long before its `14 3E` (leg 75: both on f976, the 81 first)
        fm->s7[BR_SOUND_CMD] = 0x81; fm->s7[BR_SOUND_CMD + 1] = 0x08; fm->s7[BR_SOUND_CMD + 2] = 0x01; fm->s7[BR_SOUND_CMD + 3] = 0x01;   // C2/CBF7-CC06
        fieldSoundFlush(fm->s7);                           // C2/CC09 JSL C7/0004
      }
    }
    if (getenv("CT_SHOPTRACE")) printf("exchange: f%d S0, roster %02X%02X%02X%02X%02X%02X%02X%02X%02X free %d reserve %d, P = S0 + %d\n",
                                       fm->frameNo, fm->s7[MR_FORM_PANEL], fm->s7[MR_FORM_PANEL + 1], fm->s7[MR_FORM_PANEL + 2], fm->s7[MR_FORM_PANEL + 3], fm->s7[MR_FORM_PANEL + 4], fm->s7[MR_FORM_PANEL + 5],
                                       fm->s7[MR_FORM_PANEL + 6], fm->s7[MR_FORM_PANEL + 7], fm->s7[MR_FORM_PANEL + 8], fm->s7[MR_FORM_FREE_ACTIVE_COUNT], fm->s7[MR_FORM_RESERVE_COUNT], fm->menuShellP - fm->menuShellS0);
  }
  // C2/CBBF, the song task: `LDA $2141 / BEQ` (a yield a frame while the driver is busy), C2/CBEB `14 3E 80 80`, C2/CBF7
  // `81 01 FF FF`, C2/CBE0 the `$2143 & 0F` spin, C2/8216. Its JSLs and its spin are the frames before C2/C649 (P).
  if (fm->menuExchOn && fm->menuExchSong == 3 && fm->menuShellF >= fm->menuShellS0) {
    static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
    const int priced = (ls || g_sndPaced || g_ruleAudio) && !hostSoundInstant() && g_fieldAudio;
    uint8_t po[4] = { 0, 0, 0, 0 };
    if (priced) CtAudioPorts(g_fieldAudio, NULL, po);
    if (po[1]) { if (fm->menuShellP < fm->menuShellF + 3) fm->menuShellP = fm->menuShellF + 3; }   // C2/CBC5 BEQ not taken: C2/CBC7
                                                                                 //   JSR C2/821E, a frame
    else {
      int fr = 0, fw = 0;
      // The background the two JSLs meet is the menu's, not the field's: the menu NMI C2/8420 writes $420C = $0D13
      // & 7F only on a frame the main thread finished ($0D01 >= 0, C2/843C-8446), so the upload runs with the HDMA
      // the last full NMI left. Not derived: the cost of a menu's own channels ($0D13 != 0). field_load_cost.md.
      const int menuHdmaOff = g_ruleAudio && g_fieldAudio && !(fm->s7[MR_HDMAEN_SHADOW] & 0x7F);
      if (menuHdmaOff) CtAudioSetRuleHdma(g_fieldAudio, fm->s7, 1, 0, 0, -1);
      fm->s7[BR_SOUND_CMD] = 0x14; fm->s7[BR_SOUND_CMD + 1] = 0x3E; fm->s7[BR_SOUND_CMD + 2] = 0x80; fm->s7[BR_SOUND_CMD + 3] = 0x80;   // C2/CBCC-CBF0
      fieldSoundFlush(fm->s7);                             // C2/CBF3 JSL C7/0004
      if (g_fieldAudio) { int f1 = 0; CtAudioLastPostRaster(g_fieldAudio, &f1, NULL, NULL); fr += f1; }
      fm->s7[BR_SOUND_CMD] = 0x81; fm->s7[BR_SOUND_CMD + 1] = 0x01; fm->s7[BR_SOUND_CMD + 2] = 0xFF; fm->s7[BR_SOUND_CMD + 3] = 0xFF;   // C2/CBF7-CC06 ($02 = 01, $03 = FF)
      fieldSoundFlush(fm->s7);                             // C2/CC09 JSL C7/0004
      if (g_fieldAudio) { int f2 = 0; CtAudioLastPostRaster(g_fieldAudio, &f2, NULL, NULL); fr += f2;
                          if (priced) CtAudioWaitReplyNibble(g_fieldAudio, &fw); }   // C2/CBE0-CBE6
      if (menuHdmaOff) CtAudioSetRuleHdma(g_fieldAudio, NULL, 0, 0, 0, -1);
      // The JSLs hold the CPU, so substate 0's two scans come after them (P = the posts' end + 2). (A post a busy
      // driver delayed past S0 + 2 would find C2/C649 already run and hold only the fade-in, C2/C7CB's wait on
      // $00C0: not measured, taken as P.)
      { int pe = fm->menuShellF + 2 + (priced ? fr + fw : 0);
        fm->menuShellP = pe > fm->menuShellS0 + 2 ? pe : fm->menuShellS0 + 2; }
      fm->menuExchSong = 1;
      g_mnSfxPosts += 2; g_mnSfxEvents += 2; g_mnSfxSeen = 1;
      if (getenv("CT_MENUSFX")) printf("menusfx-menu: f%d exchange song 14 3E, 81 01 FF (C2/CBBF) -- %d + %d frame(s)\n",
                                       fm->frameNo, fr, fw);
    }
  }
  if (fm->menuShellF == fm->menuShellP && fm->menuExchOn) {         // C2/C7BC-C7C0 LDX #00 / JSR C2/C649, then the build
    CtMenuExchEntry(fm->s7);
    fm->menuExch68 = 1;                                    // C2/C65A INC $68 (the task's own $68: C2/81FF / C2/8211
                                                       //   swap it per scheduler slot, so the byte is not the screen's)
    CtMenuExchValidate(fm->s7);                            // C2/CAF3's C2/C805: $0F0D, $7F, $56 for the entry cell
    fm->s7[MR_PPU_SHADOW_TM] = 0x17;                                 // C2/C7D5
    { long rl = 0; const uint8_t* rom = CtBattleRom(&rl);
      CtMenuExchWaveInit(fm->s7, rom, rl);                 // C2/CE86 (FF/F677) and C2/CE9D: BG3's wave
      if (!fm->inWorld) fieldRingMenuExchChars(fm->s7, rom && rl >= 0x3FF7D8);   // C2/CE8A's CE96
      CtMenuExchWaveTick(fm->s7, rom, rl);                 // C2/CECE's first FF/F716 (at P)
      CtMenuExchFigure(1);                             // block 7's tiles uploaded ($8240, 7E:9693)
      fm->menuExchWaveP = fm->frameNo; }
    fm->s7[MR_SPRITE_ADVANCE_BUDGET] = 2;                                    // C2/CA39 ($0D75 = 02 by C2:CA3C at P)
    // The build's C2/CB74 JSR C2/C805 -> C2/C973 asks the cursor's member to walk, and C2/F643's task plays the
    // request in this same frame's scan (P, not P + 1). menu2_form_screen.md.
    { CtMenuHost sh; memset(&sh, 0, sizeof sh); sh.mem = fm->s7;
      for (int c = 0; c < 7; c++) { sh.spriteAnim[c] = mnSprAnim[c]; sh.spriteAnimLen[c] = mnSprAnimLen[c]; }
      CtMenuSprReset(&sh); fm->menuSprBuiltAtP = 1;
      CtMenuSprFormAnims(&sh, fm->s7[MR_FORM_CURSOR_ENTRY] < 9 ? fm->s7[MR_FORM_CURSOR_ENTRY] : -1, fm->s7[MR_FORM_PICK_FIRST] < 9 ? fm->s7[MR_FORM_PICK_FIRST] : -1);
      CtMenuSprTick(&sh); }
  }
  // P: C2/8A98's task steps now, after the build above: C2/D52B spawns it at the end of C2/DACA, so on the frame
  // the build runs (P = S0 under the rule) its first step follows the build's $0DA0 = $0DA3 = 0.
  if (fm->menuShellF == fm->menuShellP && fm->menuShopOn) CtMenuShopSpawnFrame(&menuShop);
  // The shell before the screen reads input: C..C+15 the init chain (force blank), S0..P substate 0 and the
  // builder's yields / C2/DACA. The picture is black ($0D10 = 0, zeroed by C2/940D's WRAM fill) and a press
  // edge that lands here is gone by the time the handler first runs (menu_shell_timing.md sec. 2.5).
  memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  if (fm->menuShellF >= fm->menuShellS0) fieldMenuSfxTick(fm->s7);         // the mode-3 NMI's throttle drain, from S0 on
}
