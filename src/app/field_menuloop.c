// field.c main()'s frame-loop blocks around the X menu (field_menuloop.h). Moved out of field.c unchanged
// (docs/ROADMAP.md D8).
#include "rom_tables.h"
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
#endif
#include "scene.h"
#include "lz.h"          // ct_lz_load_cost: the ROM's cost of a location load
#include "ct_vm.h"
#include "field_vm.h"     // ct_vm.c / scene.c calls kept out of the oracle's headers
#include "bank7f_ram.h"   // the bytes of bank $7F by name
#include "battle.h"      // the battle module (the op 0xD8 handoff)
#include "objslot.h"     // FD/E292, FD/E39C: the location's colour animation records
#include "touchpad.h"    // on-screen gamepad (on by default on Android only)
#ifdef __ANDROID__
#endif
#include "present.h"     // window and render backend
#include "tileanim.h"    // FD/DE98, FD/E022: animated BG tiles
#ifdef CT_DATAFREE
#endif
#include "tables/ow_gullmap.h" // ROM tile -> captured gull atlas slot
#include "oam.h"            // CtActorScreenCoords
#include "menu.h"
#include "menu_cost.h"         // the menu open's NMI-off stretch, priced
#include "field_cost.h"        // the reload after a menu close, priced (C0/01A5, C0/286C)
#include "title_intro.h"        // the X-button menu entry (C0/192F -> C2/8000 mode 1)
#include "audio.h"       // sound: driver upload, $2140-43 ports
#include "wipe.h"        // window wipe C3/01E4, C3/02DD; overworld window object C6/E241
#include "seq_gwarp.h"   // the gate warp (op 0xFF $80-$8F, bank $FD)
#include "seq_race.h"    // the race (entry 0, `FF 00` / `FF 09`): logic
#include "seq_pic.h"     // the race's picture (src/core/stages/seq_racepic.c)
#include "host_text.h"
#include "field_host.h"
#include "host_world.h"
#include "field_canvas.h"  // the compositor's surface the other drawers plot through
#include "battle_draw.h"   // the battle's picture (src/render/battle_draw.c)
#include "tables/ct_charbase.h" // $CC:0000 character base stats (new game)
#include "move.h"        // CtPlayerAnimSelect, the lead's facing/anim (C0/9E84)
#include "tables/ct_ng_pan.h"      // new-game pan: start camera and length
#include "world.h"       // the overworld engine
#include "tables/ow_era_placard.h"   // the era placard, captured per era from the oracle
#include "treasure.h"
#include "field_window.h"
#include "menu_sfx.h"
#include "door_chest.h"
#include "timing_rule.h"
#include "field_collide.h"
#include "field_sprite.h"
#include "field_tilecopy.h"
#include "field_load.h"
#include "field_battle.h"
#include "field_pad.h"
#include "menu_tilebuf.h"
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
#include "world_ram.h"
#include "field_winrom.h"

// main()'s frame loop, the block under `if (getenv("CT_MENUSFX_COUNT"))`: moved out unchanged (D8).
void fieldMenuSfxCount(FieldMain* fm) {
  printf("menusfx-menu: phase=%d screen=%d opt=%d sub=%d itemrow=%d label=%d pick=%d\n",
         fm->menu.phase, fm->menu.screen, fm->menu.opt, fm->menu.statSub, fm->menu.itemRow, fm->menu.itemLabel, fm->menu.itemPicked);
  // The two entry gates the ribbon can refuse on, and the module byte they are read against, so a
  // refused Save/Form can be told from a script that never got there.
  printf("menusfx-menu-gates: ow=%d loc=%04X $027C=%02X savept=%d saveCanOpen=%d formCanOpen=%d"
         " party=%02X%02X%02X lock=%02X formSlot=%d formPick=%d\n",
         fm->inWorld, fm->s7[MR_FIELD_LOCATION] | (fm->s7[MR_FIELD_LOCATION + 1] << 8), fm->s7[MR_WORLD_LOOP_STATE], (fm->glb[B7_MENU_RULES] & 0x80) ? 1 : 0,
         CtMenuSaveCanOpen(fm->s7, fm->glb), CtMenuFormCanOpen(fm->s7, fm->glb),
         fm->s7[BR_PARTY_CHAR_ID], fm->s7[BR_PARTY_CHAR_ID + 1], fm->s7[BR_PARTY_CHAR_ID + 2], fm->glb[B7_PARTY_LOCKED], fm->menu.formSlot, fm->menu.formPick);
  // The Config screen's state (printed below as menucfg): the twelve working bytes $0D86..$0D91, the
  // three packed bytes $2990-92 (B writes them; they are in save record 0) and the button map $2993..$299B.
  // The Equip screen's state: the four equipped ids and the derived block the recompute wrote (C2/9137:
  // 7 stats +0x36..+0x3C, Atk +0x3D, Def +0x3E, the max-HP word +0x3F/+0x40), plus the candidate list.
  { const uint8_t* sh = fm->s7 + BR_CHAR_SHEET + (size_t)(fm->menu.statChar & 7) * 0x50;
    char cd[40]; int cn = fm->menu.eqCount > 6 ? 6 : fm->menu.eqCount;
    for (int q = 0; q < cn; q++) snprintf(cd + q * 2, 3, "%02X", fm->menu.eqCand[q]);
    cd[cn * 2] = 0;
    printf("menuequip: char=%d sub=%d slot=%d gear=%02X/%02X/%02X/%02X stats=%02X%02X%02X%02X%02X%02X%02X"
           " atk=%02X def=%02X hp=%d cand=%d[%s] cell=%d\n",
           fm->menu.statChar, fm->menu.statSub, fm->menu.equipSlot, sh[0x29], sh[0x27], sh[0x28], sh[0x2A],
           sh[0x36], sh[0x37], sh[0x38], sh[0x39], sh[0x3A], sh[0x3B], sh[0x3C], sh[0x3D], sh[0x3E],
           sh[0x3F] | (sh[0x40] << 8), fm->menu.eqCount, cd, fm->menu.eqCell); }
  // The Tech screen's group walk: the tab ($7E:0418), the row/scroll, and the built list as id:mp pairs.
  { CtMenuHost th; memset(&th, 0, sizeof th); th.mem = fm->s7;
    { long rl3 = 0; th.rom = CtBattleRom(&rl3); th.romLen = rl3; }
    int ti[16], tm[16], tg[16], td[16];
    int tcid = fm->s7[BR_PARTY_CHAR_ID + fm->menu.statSlot] & 7;
    if (fm->menu.statSub == 1) tcid = fm->menu.statChar & 7;
    int tnn = CtMenuTechList(&th, tcid, fm->menu.techTab, ti, tm, tg, td, 16);
    char tb[128]; int tw = 0; tb[0] = 0;
    for (int q = 0; q < tnn && tw < 100; q++)
      tw += snprintf(tb + tw, sizeof tb - tw, "%s%02X:%d%s", q ? "," : "", ti[q], tm[q], td[q] ? "d" : "");
    char tdesc[40] = "";                           // ... and the bottom bar's own string, so the
    if (fm->menu.statSub == 1 && fm->menu.techRow < tnn)     // description table CC/3A09 is graded too
      CtMenuTechDesc(fm->s7, ti[fm->menu.techRow], tdesc, sizeof tdesc);
    for (char* q = tdesc; *q; q++) { const int c = (uint8_t)*q;   // (the signs' glyph codes, DE-EF, as text)
      if (c >= 0xDE && c <= 0xEF) *q = "!?/\"\":&()'.,=-+%  "[c - 0xDE]; }
    printf("menutech: char=%d tab=%d row=%d scroll=%d n=%d [%s] desc=\"%s\"\n",
           tcid, fm->menu.techTab, fm->menu.techRow, fm->menu.techScroll, tnn, tb, tdesc); }
  // The party's live pools: what an Item use or a tech cast actually did.
  { char pl[96]; int pw = 0; pl[0] = 0;
    for (int q = 0; q < 3; q++) {
      int pid = fm->s7[BR_PARTY_CHAR_ID + q]; if (pid & 0x80) continue;
      const uint8_t* sh2 = fm->s7 + BR_CHAR_SHEET + (size_t)(pid & 7) * 0x50;
      pw += snprintf(pl + pw, sizeof pl - pw, "%s%d:%d/%d,%d/%d", pw ? " " : "", pid & 7,
                     sh2[3] | (sh2[4] << 8), sh2[0x3F] | (sh2[0x40] << 8),
                     sh2[7] | (sh2[8] << 8), sh2[9] | (sh2[10] << 8));
    }
    printf("menuparty: %s\n", pl); }
  { char w[40], k[24];
    for (int i = 0; i < 12; i++) snprintf(w + i * 2, 3, "%02X", fm->s7[MR_CFG_WORK + i]);
    for (int i = 0; i < 9; i++)  snprintf(k + i * 2, 3, "%02X", fm->s7[MR_BUTTON_MAP + i]);
    printf("menucfg: cell=%d sub=%d work=%s packed=%02X%02X%02X live=%s\n",
           fm->menu.cfgCur, fm->menu.cfgSub, w, fm->s7[BR_CONFIG_ATB], fm->s7[BR_CONFIG_CURSOR_MEMORY], fm->s7[BR_CONFIG_BATTLE_GAUGE], k); }
  printf("menusfx-menu-count: %d post(s) from %d event(s), %d silent\n",
         g_mnSfxPosts, g_mnSfxEvents, g_mnSfxSilent);
}

// main()'s frame loop, the block under `if (fm->walkScript)`: moved out unchanged (D8).
void fieldWalkScriptFrame(FieldMain* fm) {
  // The scan resumes at the token that held the last frame (a harness speed-up only: the same token is found as a
  // scan from the start finds it, and a frame number that goes back restarts it) -- a route of 3.4 M frames and
  // 10^5 tokens rescanned from its start every frame cost O(frames x tokens).
  static const char* wsCurBase = NULL; static const char* wsCurP = NULL; static int wsCurAt = 0;
  if (wsCurBase != fm->walkScript || fm->frameNo < wsCurAt) { wsCurBase = fm->walkScript; wsCurP = fm->walkScript; wsCurAt = 0; }
  const char* p = wsCurP;
  int at = wsCurAt;
  while (*p) {
    const char* tokP = p;
    char c = *p++;
    unsigned hm = 0;
    if (c == 'H') hm = (unsigned)strtoul(p, (char**)&p, 16);
    if (*p == ':') p++;
    int n = (int)strtol(p, (char**)&p, 10);
    if (fm->frameNo >= at && fm->frameNo < at + n) {
      wsCurP = tokP; wsCurAt = at;
      if (c == 'H') {
        // The word itself: what is new in it is the pad latch's business (C2/8527), so `100:2,100:2` is A held four
        // frames, one press, as on the cartridge.
        fm->wsMask = (uint16_t)hm;
        if (hm & 0x080) fm->wsDx = 1; else if (hm & 0x040) fm->wsDx = -1;
        if (hm & 0x020) fm->wsDy = 1; else if (hm & 0x010) fm->wsDy = -1;
        break;
      }
      // A letter is a physical button, as the oracle's --btnscript word is: what it does is the button map's business.
      // u/d/l/r (and the diagonals) and 'A' are held for the token's span; a/b/s/m are down on its first frame alone.
      if (c == 'u') fm->wsDy = -1;
      else if (c == 'd') fm->wsDy = 1;
      else if (c == 'l') fm->wsDx = -1;
      else if (c == 'r') fm->wsDx = 1;
      else if (c == 'z') { fm->wsDx = -1; fm->wsDy = 1; }   // diagonals (stairs): z=down-left,
      else if (c == 'x') { fm->wsDx = 1; fm->wsDy = 1; }    // x=down-right, q=up-left, e=up-right
      else if (c == 'q') { fm->wsDx = -1; fm->wsDy = -1; }
      else if (c == 'e') { fm->wsDx = 1; fm->wsDy = -1; }
      else if (c == 'A') fm->wsA = 1;
      else if (c == 'a') fm->wsA = fm->frameNo == at;
      else if (c == 'b') fm->wsB = fm->frameNo == at;
      else if (c == 's') fm->wsStart = fm->frameNo == at;
      else if (c == 'm') fm->wsX = fm->frameNo == at;
      break;
    }
    at += n;
    if (*p == ',') p++;
  }
}

// main()'s frame loop, the block under `if (fm->menu.t >= 16)`: moved out unchanged (D8).
void fieldMenuOpenFrame(FieldMain* fm) {
  // C0/011B field-state save at black: $0102-4 lead tile/facing + the $7F1D09-26 block (see the mSave declaration).
  // Its head re-requests an open message box (`011B LDA $29 / BEQ ->0129 | LDA #01 / STA $29 | LDA #00 / STA $26 |
  // STZ $27`): after the menu C0/1F87 walks 1..5 again and C0/1FCD creates the window anew (the side re-resolved,
  // the string restarted: C0/1FF4 JSR C0/20F2 -> JSL C2/0003), so a re-requested box is laid out again from its
  // start.
  if (fm->f.vm && fm->s7[MR_FIELD_TEXTBOX_STATE]) { fm->s7[MR_FIELD_TEXTBOX_STATE] = 1; fm->s7[MR_FIELD_TEXTBOX_SIDE] = 0; fm->s7[MR_FIELD_TEXTBOX_HEIGHT] = 0; fm->tbLastIdx = -1; }
  fieldMenuStash(fm->s7, (int)fm->lead.px >> 4, (int)fm->lead.py >> 4, fm->lead.facing);
  mSave.px = fm->lead.px; mSave.py = fm->lead.py; mSave.pz = fm->lead.plane; mSave.pfac = fm->lead.facing;   // camera lives in mem.s (VM frozen)
  // C0/013D-0164: `LDA $97,X / BMI / TAY`: slot k's object is the one the slot table $0197/$0199/$019B names, not
  // an object whose $1100 mode reads k (a scene's party ops rewrite the table before the menu opens), and an empty
  // slot (bit 7) writes nothing: its $7F:1D09 record keeps what the last save left. The records are the WRAM
  // image's, written above; the way out (C0/1A6F) reads them from there.
  mSave.valid = 1;
  // ROM $7E:0194-0196, the party shadow C0/1A1B compares against on the way out. Taken here,
  // with the rest of the C0/011B field-state save, so a Form exchange is detectable at close.
  mSave.party[0] = fm->s7[BR_PARTY_CHAR_ID]; mSave.party[1] = fm->s7[BR_PARTY_CHAR_ID + 1]; mSave.party[2] = fm->s7[BR_PARTY_CHAR_ID + 2];
  if (fm->inWorld) { fieldRingForget(); g_ringForeign = 1; fieldMapVouchForget(); fieldCharsKnown(0); mbOpen(0); }   // (the overworld's image is not the field's)
  else { fieldRingMenuOpen(fm->menu.exchOn != 0, fm->menu.loaderOn != 0,     // C2/8096 -> C2/940D + records (and C2 works in $7E:3000-$669F)
                           MENU_RIBBON() && !fm->menuTest);   // (the ribbon's mode: mb*; not the --menutest tour)
         g_ringForeign = 0; fieldMapVouchForget(); }
  fm->menu.phase = 2; fm->menu.t = 0; fm->menu.sprBuiltAtP = 0;

  { CtMenuHost lh; CtMenuInput in; fieldMenuInputOf(fm, &lh, &in); menuOpenTimes(&in); }
  // The mode-3 shell is up: C0/1958 -> C0/1960 JSL $C2:8000 -> C2/8064 -> C2/8068 JSR C2/8096, the five-command
  // prelude, the open's first sound. C2/8133 (the mode-1 open) unpacks the config $2990-92 into $0D86..$0D91 and
  // C2/C3B5 / C2/C43A lay the nav table at $7E:9380. menu_shell_timing.md.
  memcpy(fm->menu.stash, fm->s7 + MR_FIELD_BLOCK, 0x14E0); fm->menu.stashOw = 0;   // C0/011B, before C0/1960 `JSL $C2:8000`
  menuShellPrelude(fm->s7, fm->menu.nameOn ? "naming" : fm->menu.loaderOn ? "loader" : "menu");   // C2/8068 JSR C2/8096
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
    uint16_t e3[2] = { (uint16_t)(CtWorldScrollAt(fm->wd.wram, WR_BG1HOFS_SHADOW) >> 3), (uint16_t)(CtWorldScrollAt(fm->wd.wram, WR_BG2HOFS_SHADOW) >> 3) };
    uint16_t e7[2] = { (uint16_t)(CtWorldScrollAt(fm->wd.wram, WR_BG1VOFS_SHADOW) >> 3), (uint16_t)(CtWorldScrollAt(fm->wd.wram, WR_BG2VOFS_SHADOW) >> 3) };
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
      fm->ow.entryEarly = ct_nmi_wait_frames(owW) == (int)(owW / 346886L);
      if (getenv("CT_LOADCOST")) printf("loadwalk: world NMI at C2/23CC %s (%ld into its frame)\n",
                                        fm->ow.entryEarly ? "taken at once" : "at the next vblank", owW % 346886L);
      if (getenv("CT_LOADCOST")) printf("loadwalk: world %d -- %ld cycles, %d packet(s), cells %02X/%02X %02X/%02X\n",
                                        fm->haveWorld ? fm->wd.world : 0, owW, owN, e3[0], e7[0], e3[1], e7[1]);
    } else {
      if (getenv("CT_LOADCOST")) printf("loadwalk: world %d -- NOT WALKED: %s\n", fm->haveWorld ? fm->wd.world : 0, owWhy ? owWhy : "?");
      fm->ow.entryEarly = 0;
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

  fm->ow.enterCd = 20; fm->pendKind = 0; fm->loadFadeF0 = fm->frameNo;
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

// What the picture keeps of the room's VRAM, built again as the field comes back from a menu (fieldMenuReturn).
typedef struct { FieldMain* fm; } FieldMenuBack;
static void fieldMenuCharsBack(void* c) {
  FieldMain* fm = ((FieldMenuBack*)c)->fm;
  // 01C3 C0/0960 -> C0/6D2F: the location's BG1/BG2 characters DMA'd to VRAM $2000 again, the animated
  // records' slots with them: until each record's next step (FD/E022) the picture shows the tileset's own
  // graphics there. menu_shell_timing.md section 10.
  if (fm->f.sd) { static uint8_t vb[0x6000];
    for (int i = 0; i < 0x3000; i++) { vb[2 * i] = (uint8_t)g_fieldVram[0x2000 + i]; vb[2 * i + 1] = (uint8_t)(g_fieldVram[0x2000 + i] >> 8); }
    if (CtFieldSceneTileDma(fm->f.sd, 0x2000, vb, 0x6000)) g_irqMapDirty = 1; }   // (the flag re-bakes the BG)
  if (fm->f.sd) CtFieldSceneTileFrom(fm->f.sd, 0x2000, 0x6000, -1);   // ...and they are the load's again
}
static void fieldMenuTilemapsBack(void* c) { FieldMain* fm = ((FieldMenuBack*)c)->fm; fieldEntryTilemapFill(&fm->f, fm->scene); }

// main()'s frame loop, the block under `} else if (fm->menu.phase == 4)`: moved out unchanged (D8).
void fieldMenuCloseFrame(FieldMain* fm) {
  // C2/83CA's fade-out, one step a frame over the frozen image; the frame after it reaches 0 is the RTL (C2/82C1:
  // `$2100 = 80`, restore the stack, RTL): B .. B+6 = 13 .. 1, B+7 = 0, RTL at B+8 from a full 15 (sec. 3.1).
  if (fm->menu.bri > 0) {
    fm->menu.bri = (fm->menu.bri - 2 < 0) ? 0 : fm->menu.bri - 2;
    if (fm->menu.loaderOn) fm->menu.ldrFadeF++;
    // Screen $07's close is C2/CC0E's own fade (C2/83CA), not C2/82B2's: no task is killed until the song is back,
    // so BG3's wave (FF/F716) and C2/F643's sprite blocks go on under the fade. menu2_form_screen.md.
    if (fm->menu.exchOn && fm->menu.exchDrawn) {
      CtMenuHost mh;
      fieldMenuHost(fm, &mh);
      CtMenuSprTick(&mh);
      fieldMenuExchDraw(fm, &mh, fm->menuFrozen);
    }
    g_frameScreen = (CtFrameScreen){ .level = fm->menu.bri, .levelOver = 15, .over = 0, .blankFrom = CAMH, .motLevel = fm->menu.bri };   // (the frame's screen part)
    for (size_t i = 0; i < (size_t)CAMW * CAMH * 3; i++) fm->fb[i] = (uint8_t)(fm->menuFrozen[i] * g_frameScreen.level / 15);
  } else if (fm->menu.exchOn && fm->menu.exchSong == 1 && menuExchBusy()) {
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);            // C2/CC28 `LDA $2141 / BEQ` -- C2/CC2E JSR C2/821E: the driver
                                                       //   still answers the `81 08`
  } else if (fm->menu.exchOn && fm->menu.exchSong == 1) {
    // Screen $07's close, C2/CC23-CC4B after its C2/83CA: the song put back (`$2141` = 0, `11 <$0F0E> 80 80`
    // (C2/CBEB) and `81 10 xx xx` with xx = $04FB, or FF when it is 0 (C2/CBF7)) before C2/C802 JMP C2/82B2's RTL.
    // Their JSLs (the field song's upload) are frames of black before the RTL.
    int fr = 0;
    fm->s7[BR_SOUND_CMD] = 0x11; fm->s7[BR_SOUND_CMD + 1] = (uint8_t)fm->menu.exchOld; fm->s7[BR_SOUND_CMD + 2] = 0x80; fm->s7[BR_SOUND_CMD + 3] = 0x80;
    fieldSoundFlush(fm->s7);
    if (g_fieldAudio) { int f1 = 0; CtAudioLastPostRaster(g_fieldAudio, &f1, NULL, NULL); fr += f1; }
    uint8_t v = fm->s7[MR_SONG_VOLUME_BACK] ? fm->s7[MR_SONG_VOLUME_BACK] : 0xFF;
    fm->s7[BR_SOUND_CMD] = 0x81; fm->s7[BR_SOUND_CMD + 1] = 0x10; fm->s7[BR_SOUND_CMD + 2] = v; fm->s7[BR_SOUND_CMD + 3] = v;
    fieldSoundFlush(fm->s7);
    if (g_fieldAudio) { int f2 = 0; CtAudioLastPostRaster(g_fieldAudio, &f2, NULL, NULL); fr += f2; }
    g_mnSfxPosts += 2; g_mnSfxEvents += 2; g_mnSfxSeen = 1;
    { static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
      fm->menu.exchHold = ((ls || g_sndPaced || g_ruleAudio) && !hostSoundInstant()) ? fr : 0; }
    fm->menu.exchSong = 2;
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
    if (getenv("CT_MENUSFX")) printf("menusfx-menu: exchange close 11 %02X, 81 10 %02X (C2/CC33) -- %d frame(s)\n",
                                     fm->menu.exchOld, v, fr);
  } else if (fm->menu.exchHold > 0) {
    fm->menu.exchHold--;
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  } else if (fm->menu.exchOn && fm->menu.exchSong == 0 && !fm->menu.exchTail) {
    // Screen $07's close with no song to put back ($0F0F = 0): C2/C7FF `JSR C2/CC0E / JMP C2/82B2`. C2/82B2 runs
    // C2/83CA again on $0D10 = 0 (C2/8403 -> C2/821E): one more NMI-on frame before C2/82C1's $2100 = 80 and the
    // RTL; the song path has the same wait. menu_shell_timing.md.
    fm->menu.exchTail = 1;
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  } else {
    // ---- The RTL (R): back in the caller (C0/1964 X / C0/0D1C shop / C2/2556 overworld).
    long reloadS1 = -1; const char* reloadS1Why = NULL;    // the C0/0206 run's CPU time (CtSceneSlot1Cycles)
    if (fm->menu.stashOw == 0) memcpy(fm->s7 + MR_FIELD_BLOCK, fm->menu.stash, 0x14E0);          // C0/01A5 -> C0/0905
    else if (fm->menu.stashOw == 1) { worldStashLoad(fm->s7, fm->menu.stash);      // C2/2E72
           worldUploadQueueEmpty(fm->s7);                                       // C2/2560 JSR C2/03EF
           if (fm->haveWorld) { worldReloadMenuScratch(&fm->assets, &fm->wd);   // ...and C2/2C93: its decompressions into WRAM,
             worldReloadVram(&fm->assets, &fm->wd); } }                        // the sheets and palettes (C2/2CC1, the shadow $0920 too)
    fm->menu.stashOw = -1;
    // Menu exit (C2/82B4 RTL -> field resume C0/1964-1984). The ROM re-runs the field load chain
    // (C0/01A5: VRAM rebuild + $7F2000 script re-decompress) because the menu overwrote them. The port
    // keeps the CtScene alive across the menu (destroying it would reset the event VM, which the ROM
    // does not do), so the exit restages what the chain rebuilds and reconciles the party (C0/1A03).
    if (mSave.valid && fm->f.vm) {                       // C0/011B restore -- field only (no scene out
      //                                                  on the overworld; mSave.valid is 0 there)
      FieldMenuBack cc = { fm };
      const CtFieldMenuReturn ret = { .loc = fm->scene, .cols = fm->f.C.cw, .rows = fm->f.C.ch, .frameNo = fm->frameNo,
        .hand = menuFont ? menuFont + 0x600 : NULL, .before = mSave.party, .ctx = &cc, .characters = fieldMenuCharsBack, .tilemaps = fieldMenuTilemapsBack };
      const int textPalette = fieldMenuReturn(fieldWram(), fm->f.vm, &ret, &reloadS1, &reloadS1Why);
      fm->lead.px = mSave.px; fm->lead.py = mSave.py; fm->lead.plane = mSave.pz; fm->lead.facing = mSave.pfac;
      if (textPalette) fieldWindowFromRom(CtWramSys(fieldWram()));    // C0/2887 JSR C0/70E9 (the reload's C0/01C9 was the rows)
    }
    if (fm->menuTest && fm->f.vm) {                            // resume-instant fidelity vs the press instant
      mtSnapshot(fm->f.vm, fm->lead.px, fm->lead.py, fm->lead.plane, fm->lead.facing, &fm->mtPost);
      fm->mtResumeOk = (memcmp(&fm->mtPre, &fm->mtPost, sizeof fm->mtPre) == 0);
    }
    if (fm->inWorld) {
      // The overworld's return (C2/2556 -> C2/2E72 -> C2/03EF -> C2/2C93 -> C2/2566, menu_shell_timing.md 3.3),
      // NMI off: C2/2E72's MVNs (0x60F8 bytes at 46 master cycles), C2/2C93's rebuild (ct_lz_world_return_cost)
      // and the measured remainder CT_OW_RETURN_REST (derived like CT_OW_LOAD_REST); then C2/2566's fade-in
      // object.
      const long cyc = worldReturnCycles(fm->haveWorld ? fm->wd.world : 0);
      fm->menu.reloadW = (int)((cyc + CT_LOAD_FRAME_CYCLES - 1) / CT_LOAD_FRAME_CYCLES);
      fm->menu.reloadT = 0; fm->menu.phase = 5; fm->menu.t = 0;
      if (getenv("CT_MENUSHELL")) printf("menushell: f%d RTL world, return %ld cycles = %d frame(s)\n",
                                         fm->frameNo, cyc, fm->menu.reloadW);
    }
    else {
      // The field's reload (C0/01A5 .. C0/286C, menu_shell_timing.md section 10): one NMI-off stretch from C0/0B5D
      // to C0/0B28's vblank wait C0/0B38, priced over the state just restored (field_cost.c). W = floor(C / F)
      // black frames follow the RTL's, + 1 by ct_nmi_wait_frames. Not ported: a leg the walk does not cover falls
      // back to the location-load estimate and says so.
      fm->menu.reloadW = fieldMenuReloadFrames(fm->s7, (fm->menu.shopOn || fm->menu.nameOn || fm->menu.savePtOn) ? CT_RELOAD_CALLER_C8 : CT_RELOAD_CALLER_X,
                                               reloadS1, reloadS1Why, fm->frameNo);
      fm->menu.reloadT = 0; fm->menu.phase = 5; fm->menu.t = 0;
    }
    memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  }
  if (fm->menu.phase == 4) fm->s7[MR_INIDISP_SHADOW] = (uint8_t)fm->menu.bri;  // C2/83F5 / C2/83E5 (the RTL frame leaves it to C0/0905)
}

// main()'s frame loop, the block under `} else if (fm->menu.phase == 2 && fm->menu.shellF <= fm->menu.shellP)`: moved out unchanged (D8).
void fieldMenuFrame(FieldMain* fm) {
  CtMenuHost lh; CtMenuInput in; fieldMenuInputOf(fm, &lh, &in);
  int shopNo = fm->menu.shopOn && fm->menu.shellF == fm->menu.shellS0 ? CtSceneShop(fm->f.vm) & 0x3F : 0;
  { const char* fsn = getenv("CT_SHOPNO"); if (fsn) shopNo = (int)strtol(fsn, NULL, 16) & 0x3F; }   // test only
  menuOpenStep(&in, shopNo);
  // C2/CBBF, the song task: `LDA $2141 / BEQ` (a yield a frame while the driver is busy), C2/CBEB `14 3E 80 80`, C2/CBF7
  // `81 01 FF FF`, C2/CBE0 the `$2143 & 0F` spin, C2/8216. Its JSLs and its spin are the frames before C2/C649 (P).
  if (fm->menu.exchOn && fm->menu.exchSong == 3 && fm->menu.shellF >= fm->menu.shellS0) {
    static int ls = -1; if (ls < 0) ls = getenv("CT_AUDIO_LOCKSTEP") ? 1 : 0;
    const int priced = (ls || g_sndPaced || g_ruleAudio) && !hostSoundInstant() && g_fieldAudio;
    uint8_t po[4] = { 0, 0, 0, 0 };
    if (priced) CtAudioPorts(g_fieldAudio, NULL, po);
    if (po[1]) { if (fm->menu.shellP < fm->menu.shellF + 3) fm->menu.shellP = fm->menu.shellF + 3; }   // C2/CBC5 BEQ not taken: C2/CBC7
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
      { int pe = fm->menu.shellF + 2 + (priced ? fr + fw : 0);
        fm->menu.shellP = pe > fm->menu.shellS0 + 2 ? pe : fm->menu.shellS0 + 2; }
      fm->menu.exchSong = 1;
      g_mnSfxPosts += 2; g_mnSfxEvents += 2; g_mnSfxSeen = 1;
      if (getenv("CT_MENUSFX")) printf("menusfx-menu: f%d exchange song 14 3E, 81 01 FF (C2/CBBF) -- %d + %d frame(s)\n",
                                       fm->frameNo, fr, fw);
    }
  }
  if (fm->menu.shellF == fm->menu.shellP && fm->menu.exchOn) {         // C2/C7BC-C7C0 LDX #00 / JSR C2/C649, then the build
    CtMenuHost sh; memset(&sh, 0, sizeof sh); sh.mem = fm->s7;
    for (int c = 0; c < 7; c++) { sh.spriteAnim[c] = mnSprAnim[c]; sh.spriteAnimLen[c] = mnSprAnimLen[c]; }
    menuExchangeBuild(&fm->menu, fm->s7, &sh, !fm->inWorld, fm->frameNo);
  }
  // P: C2/8A98's task steps now, after the build above: C2/D52B spawns it at the end of C2/DACA, so on the frame
  // the build runs (P = S0 under the rule) its first step follows the build's $0DA0 = $0DA3 = 0.
  if (fm->menu.shellF == fm->menu.shellP && fm->menu.shopOn) CtMenuShopSpawnFrame(&menuShop);
  // The shell before the screen reads input: C..C+15 the init chain (force blank), S0..P substate 0 and the
  // builder's yields / C2/DACA. The picture is black ($0D10 = 0, zeroed by C2/940D's WRAM fill) and a press
  // edge that lands here is gone by the time the handler first runs (menu_shell_timing.md sec. 2.5).
  memset(fm->fb, 0, (size_t)CAMW * CAMH * 3);
  if (fm->menu.shellF >= fm->menu.shellS0) fieldMenuSfxTick(fm->s7);         // the mode-3 NMI's throttle drain, from S0 on
}
