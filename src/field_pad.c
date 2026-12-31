// The field host's controller (field_pad.h). Moved out of field.c unchanged (docs/ROADMAP.md D8).
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#include "scene.h"
#include "assets.h"
#include "ct_vm.h"
#include "field_vm.h"
#include "move.h"
#include "collision.h"
#include "player.h"
#include "field_ram.h"
#include "menu_ram.h"
#include "motion.h"
#include "tileanim.h"
#include "objslot.h"
#include "battle.h"
#include "audio.h"
#include "field_host.h"
#include "field_collide.h"
#include "field_window.h"
#include "overlay.h"
#include "touchpad.h"
#include "field_pad.h"

// The controller word, in LakeSnes serial order (B = 0x001 Y = 0x002 Sel = 0x004 St = 0x008 Up = 0x010 Down = 0x020
// Left = 0x040 Right = 0x080 A = 0x100 X = 0x200 L = 0x400 R = 0x800). One definition for everything handed the pad:
// the oracle's drive on the field and the overworld (both machines must get the same buttons on the same frame) and the
// port's own pad latch (fieldPadNmi), so the ROM's input bytes $00F0-$00FB are made from what the oracle is given.
// The keys are fieldKeyPad's (below); b/s/m are the drive grammar's B/START/X edges; CT_HOLDBTN="mask@from:len,..." ORs
// a mask in CT's $00F2 layout (A=80 X=40 L=20 R=10 B=08 Y=04 Sel=02 St=01) over a frame window (a test hook: the drive
// grammar has no Y/L/R/Select tokens and scene 7's autorun polls them).
// The keyboard as a pad, the default bindings:
//   A = Z   B = X   X = A   Y = S   L = D   R = C   Select = Backspace   Start = Enter   d-pad = the arrows
// The player's bindings (settings.h, the F1 overlay's Controls tab): each SNES button has up to two keys and one
// controller button; the defaults are the table above. The left stick also drives the d-pad when padStick is set.
const uint16_t PAD_OF_BTN[CT_BTN_COUNT] = {
  PAD_UP, PAD_DOWN, PAD_LEFT, PAD_RIGHT, PAD_A, PAD_B, PAD_X, PAD_Y, PAD_L, PAD_R, PAD_SEL, PAD_ST };
SDL_GameController* g_pad;                 // the player's controller, the first connected (an interactive run only)
// The next one connected: the console's controller 2, with the same bindings. The game hears it in the menu's NMI alone (C2/848A
// `LDA $421A / STA $041F`, fieldPad2Serial), so nothing else here reads it. The fight's own read, C1/834B `LDA $421B / AND #20`,
// is dead code: C1/8345 `LDA $C1FFFF / BEQ` jumps over it, and that byte is 00.
static SDL_GameController* g_pad2;
#define PAD_STICK_DEAD 16000
static uint16_t padStickOf(SDL_GameController* pad) {
  if (!pad || !CtSettingsGet()->padStick) return 0;
  int x = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTX);
  int y = SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY);
  uint16_t ob = 0;
  if (x > PAD_STICK_DEAD) ob |= PAD_RIGHT; else if (x < -PAD_STICK_DEAD) ob |= PAD_LEFT;
  if (y > PAD_STICK_DEAD) ob |= PAD_DOWN;  else if (y < -PAD_STICK_DEAD) ob |= PAD_UP;
  return ob;
}
uint16_t fieldStickPad(void) { return padStickOf(g_pad); }
static uint16_t padWordOf(SDL_GameController* pad) {   // what a controller holds, stick and all
  const CtSettings* st = CtSettingsGet();
  uint16_t ob = padStickOf(pad);
  for (int b = 0; pad && b < CT_BTN_COUNT; b++)
    if (st->pad[b] >= 0 && SDL_GameControllerGetButton(pad, (SDL_GameControllerButton)st->pad[b])) ob |= PAD_OF_BTN[b];
  return ob;
}
// The fingers on the virtual gamepad (touchpad.h), as the same buttons: like the stick, a level with no events.
uint16_t fieldTouchPad(void) {
  if (!g_touchOn) return 0;
  uint32_t m = CtTouchPadButtons();
  uint16_t ob = 0;
  for (int b = 0; b < CT_BTN_COUNT; b++) if (m & (1u << b)) ob |= PAD_OF_BTN[b];
  return ob;
}
uint16_t fieldKeyPad(void) {
  const Uint8* kb = SDL_GetKeyboardState(NULL);   // whatever a human is holding
  const CtSettings* st = CtSettingsGet();
  uint16_t ob = 0;
  if (kb)
    for (int b = 0; b < CT_BTN_COUNT; b++)
      for (int k = 0; k < CT_BIND_KEYS; k++)
        if (st->keys[b][k] > 0 && st->keys[b][k] < SDL_NUM_SCANCODES && kb[st->keys[b][k]]) ob |= PAD_OF_BTN[b];
  ob |= padWordOf(g_pad);
  ob |= fieldTouchPad();
  return ob;
}
// The pad buttons a key event names (0 = none): the edge half of fieldKeyPad, for the event loop.
uint16_t fieldKeyPadOf(SDL_Scancode sc) {
  const CtSettings* st = CtSettingsGet();
  uint16_t ob = 0;
  for (int b = 0; b < CT_BTN_COUNT; b++)
    for (int k = 0; k < CT_BIND_KEYS; k++) if (st->keys[b][k] && st->keys[b][k] == (int)sc) ob |= PAD_OF_BTN[b];
  return ob;
}
uint16_t fieldPadButtonOf(int button) {      // ...and a controller button event
  const CtSettings* st = CtSettingsGet();
  uint16_t ob = 0;
  for (int b = 0; b < CT_BTN_COUNT; b++) if (st->pad[b] >= 0 && st->pad[b] == button) ob |= PAD_OF_BTN[b];
  return ob;
}
static SDL_JoystickID padId(SDL_GameController* pad) {
  return pad ? SDL_JoystickInstanceID(SDL_GameControllerGetJoystick(pad)) : -1;
}
static const char* g_vpads;                  // CT_VPADS (below): the run's controllers are its own
void fieldPadOpen(void) {                    // the first controller SDL knows, if none is open, and the next one
  for (int i = 0; i < SDL_NumJoysticks() && !(g_pad && g_pad2); i++) {
    const SDL_JoystickID id = SDL_JoystickGetDeviceInstanceID(i);
    if (!SDL_IsGameController(i) || id == padId(g_pad) || id == padId(g_pad2)) continue;
    if (g_vpads && !SDL_JoystickIsVirtual(i)) continue;
    SDL_GameController* pad = SDL_GameControllerOpen(i);
    if (!g_pad) g_pad = pad; else g_pad2 = pad;
  }
  CtOverlaySetPad(g_pad);
}
// The controllers' events, for whoever polls (the frame, the F1 window). The player's controller gone, the other one takes its
// place. A button is an event of the player's controller alone.
int fieldPadEvent(const SDL_Event* e) {
  if (e->type == SDL_CONTROLLERDEVICEADDED) { fieldPadOpen(); return 1; }
  if (e->type == SDL_CONTROLLERDEVICEREMOVED) {
    if (g_pad && e->cdevice.which == padId(g_pad)) {
      SDL_GameControllerClose(g_pad); g_pad = g_pad2; g_pad2 = NULL; g_padUsed = 0; fieldPadOpen();
    } else if (g_pad2 && e->cdevice.which == padId(g_pad2)) {
      SDL_GameControllerClose(g_pad2); g_pad2 = NULL; fieldPadOpen();
    }
    return 1;
  }
  return (e->type == SDL_CONTROLLERBUTTONDOWN || e->type == SDL_CONTROLLERBUTTONUP) && e->cbutton.which != padId(g_pad);
}
// CT_VPADS="+N@f,-N@f,N:mask@f:len,..." (harness): SDL's virtual controllers in place of the machine's, through all of the above
// -- number N (0-3) is connected or disconnected at frame f, or holds buttons (serial masks, as CT_HOLDBTN2; 1000 = the button that opens the options,
// 2000 = the left stick to the right). The F1 window's frames count on. A line is printed when what the game makes of them changes.
void fieldPadTest(int inOptions) {
  static int frameNo = -1;
  static SDL_JoystickID vid[4] = { -1, -1, -1, -1 };
  static char was[80];
  if (++frameNo == 0 && (g_vpads = getenv("CT_VPADS")) != NULL) {
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1");
    SDL_InitSubSystem(SDL_INIT_GAMECONTROLLER);
  }
  if (!g_vpads) return;
  const CtSettings* st = CtSettingsGet();
  unsigned hold[4] = { 0 };
  for (const char* q = g_vpads; *q; ) {
    unsigned n = 0, mask = 0; int f = 0, len = 0;
    if (sscanf(q, "+%u@%d", &n, &f) == 2 && n < 4 && f == frameNo && vid[n] < 0)
      vid[n] = SDL_JoystickGetDeviceInstanceID(SDL_JoystickAttachVirtual(SDL_JOYSTICK_TYPE_GAMECONTROLLER, SDL_CONTROLLER_AXIS_MAX,
                                                                        SDL_CONTROLLER_BUTTON_MAX, 0));
    else if (sscanf(q, "-%u@%d", &n, &f) == 2 && n < 4 && f == frameNo) {
      for (int i = SDL_NumJoysticks() - 1; i >= 0; i--)
        if (SDL_JoystickGetDeviceInstanceID(i) == vid[n]) { SDL_JoystickDetachVirtual(i); vid[n] = -1; break; }
    } else if (sscanf(q, "%u:%x@%d:%d", &n, &mask, &f, &len) == 4 && n < 4 && frameNo >= f && frameNo < f + len) hold[n] |= mask;
    else if (sscanf(q, "bg@%d", &f) == 1 && f == frameNo) { SDL_Event e = { SDL_APP_WILLENTERBACKGROUND }; SDL_PushEvent(&e); }
    else if (sscanf(q, "end@%d", &f) == 1 && f == frameNo) _Exit(0);
    while (*q && *q != ',') q++;
    if (*q == ',') q++;
  }
  for (int n = 0; n < 4; n++) {
    SDL_Joystick* j = vid[n] >= 0 ? SDL_JoystickFromInstanceID(vid[n]) : NULL;   // (open only once the game opened it)
    if (!j) continue;
    for (int b = 0; b < CT_BTN_COUNT; b++) SDL_JoystickSetVirtualButton(j, st->pad[b], (hold[n] & PAD_OF_BTN[b]) != 0);
    SDL_JoystickSetVirtualButton(j, CT_PAD_OPTIONS_BUTTON, (hold[n] & 0x1000) != 0);
    SDL_JoystickSetVirtualAxis(j, SDL_CONTROLLER_AXIS_LEFTX, hold[n] & 0x2000 ? 32767 : 0);
  }
  int one = -1, two = -1; char now[80];
  for (int n = 0; n < 4; n++) if (vid[n] >= 0) { if (vid[n] == padId(g_pad)) one = n; if (vid[n] == padId(g_pad2)) two = n; }
  snprintf(now, sizeof now, "one=%d %03X two=%d %03X used=%d options=%d", one, fieldKeyPad(), two, padWordOf(g_pad2), g_padUsed, inOptions);
  if (strcmp(was, now)) { printf("[pads] f%d %s\n", frameNo, now); fflush(stdout); snprintf(was, sizeof was, "%s", now); }
}

uint16_t fieldLockInputBits(int scripted, int dx, int dy, int a, int b, int st, int x, int frameNo) {
  uint16_t ob = fieldKeyPad();
  if (scripted) {                                 // headless drive, on top (kb is all-zero there)
    if (dx > 0) ob |= 0x080; else if (dx < 0) ob |= 0x040;
    if (dy > 0) ob |= 0x020; else if (dy < 0) ob |= 0x010;
    if (a) ob |= 0x100;
    if (b) ob |= 0x001;
    if (st) ob |= 0x008;
    if (x) ob |= 0x200;
    // CT_RUN: the drive holds B (the factory map's Dash, C2/FCA9, $2996 = 08) while it holds a direction, as the
    // oracle drives beside it do (door_list_cmp.py). It reaches the lead through the pad latch ($00F8 bit 1, C0/8925).
    { static int rh = -1; if (rh < 0) rh = getenv("CT_RUN") != NULL;
      if (rh && (dx || dy)) ob |= 0x001; }
  }
  { static const char* hb = (const char*)1;
    if (hb == (const char*)1) hb = getenv("CT_HOLDBTN");
    if (hb) { const char* q = hb;
      while (*q) { unsigned mk = 0, f0 = 0, ln = 0;
        if (sscanf(q, "%x@%u:%u", &mk, &f0, &ln) == 3 && (unsigned)frameNo >= f0 && (unsigned)frameNo < f0 + ln) {
          static const uint16_t SER[8] = { 0x008, 0x004, 0x002, 0x001, 0x800, 0x400, 0x200, 0x100 };   // $00F2 bit 0..7
          for (int k = 0; k < 8; k++) if (mk & (1u << k)) ob |= SER[k];
          static const uint16_t DPAD[4] = { 0x080, 0x040, 0x020, 0x010 };   // bits 8..11 = $00F3 bit 0..3: R, L, Down, Up
          for (int k = 0; k < 4; k++) if (mk & (0x100u << k)) ob |= DPAD[k];
        }
        while (*q && *q != ',') q++;  if (*q == ',') q++; } } }
  return ob;
}

// C2/84D2 (`JSL C2/8002`), the pad latch, called from all three modules' NMI (field C0/EC15, overworld C2/031B, battle
// CD/091A / CD/09C6): C2/84EC (auto-joypad $4218/$4219 -> held $F2/$F3, previous $FE/$FF, new $F0/$F4, autorepeat),
// C2/8545 (the button config $2993-$299A -> $F6-$FB) and C2/85AE (the play clock, CtMenuClockTick). CtJoypadPoll is the
// first two. The latch is built from this frame's word, before the tick (this host's phase convention); the battle
// keeps the previous frame's (g_padAutoRead). disasm/notes/frame_wiring.md.
// Controller 2's word. The game reads it in the menu alone (C2/848A); CT_HOLDBTN2 = "mask@from:len,..." holds buttons there
// (serial masks, as `--btnscript`; harness).
static uint16_t fieldPad2Serial(int frameNo) {
  static const char* spec = (const char*)1;
  uint16_t ob = padWordOf(g_pad2);
  if (spec == (const char*)1) spec = getenv("CT_HOLDBTN2");
  for (const char* q = spec; q && *q; ) {
    unsigned mask = 0, from = 0, len = 0;
    if (sscanf(q, "%x@%u:%u", &mask, &from, &len) == 3 && (unsigned)frameNo >= from && (unsigned)frameNo < from + len) ob |= (uint16_t)mask;
    while (*q && *q != ',') q++;
    if (*q == ',') q++;
  }
  return ob;
}
uint16_t g_padAutoRead = 0;   // the battle's $4218 | $4219 << 8: the previous frame's controller
// CT_WS_BATTLE_LEAD=1 (harness only, route drives): the battle takes this frame's word instead. A route drives the
// port's keys one frame after the cartridge's, so without it the battle meets each press one frame late (four at a
// menu pass's edge). Nothing changes for a human or for CT_BATTLE_SCRIPT drives.
uint16_t g_padNow = 0;
// C2/851B's soft reset: the latch met L+R+Select+Start alone (`CMP #3030` -> `JML C0FF00`); the frame loop takes the
// cold init C0/000E in the latch's own frame, the way CF/E702's `JML C0:FF00` is taken.
int g_padSoftReset = 0;
// The F1 options' "Restart the game" (field_flow.c fieldResetAsk): the next latch that listens takes it as the combo. The
// player's own buttons are left as they are.
int g_padResetAsk = 0;

static uint16_t fieldPadPort(uint16_t serial) {
  static uint16_t prevPort = 0;
  uint16_t port = CtJoypadPort(serial);
  g_padAutoRead = prevPort; g_padNow = port;
  prevPort = port;
  return port;
}
void fieldPadNmi(uint16_t serial) {
  uint16_t port = fieldPadPort(serial);
  if (CtJoypadPoll(CtWramSys(fieldWram()), port)) g_padSoftReset = 1;
  if (g_padResetAsk) g_padSoftReset = 1;
}
// ...and an NMI that reads no pad (a fight's until its band is armed, `$7E` = 0: CD/0C95 -> CD/09F1): the register alone.
void fieldPadNmiDeaf(uint16_t serial) { (void)fieldPadPort(serial); }

// C2/8473, the menu NMI's step around the same latch: the rate of the repeat. A fast-scroll request ($0D18, C2/EA5E: START held
// in a list that scrolls) makes this frame's countdown 1, so what is held repeats at once; after the latch $0D19 is 1 while
// nothing but START is held and steps down to 0 on each frame `$F4` has something, and picks the reload of C2/84D0: 32 frames
// before the first repeat, then 5. The request stands for one frame (C2/84BB). menu2_config_toggles.md, AV-4.
void fieldPadMenuNmi(uint16_t serial, int frameNo) {
  static const uint8_t period[2] = { 0x05, 0x20 };                      // C2/84D0
  uint8_t* m = CtWramSys(fieldWram());
  if (m[MR_FAST_SCROLL_REQ]) m[FR_PAD_REPEAT_RELOAD] = m[FR_PAD_REPEAT_COUNT] = 1;   // 28476-2847F
  fieldPadNmi(serial);                                                  // 28487 JSR C2/84EC
  const uint16_t port2 = CtJoypadPort(fieldPad2Serial(frameNo));        // 2848A LDA $421A / STA $041F
  m[MR_PAD2_HELD] = (uint8_t)port2; m[MR_PAD2_HELD + 1] = (uint8_t)(port2 >> 8);
  if (!((m[MR_PAD_HELD] & 0xFE) | m[MR_PAD_HELD + 1])) m[MR_PAD_REPEAT_RATE] = 1;    // 28496 AND #FFFE / BEQ; 284AB
  else if (m[MR_PAD_NAV] | m[MR_PAD_NAV + 1]) m[MR_PAD_REPEAT_RATE] = 0;             // 2849E-284A7: DEC, floor 0
  m[FR_PAD_REPEAT_RELOAD] = period[m[MR_PAD_REPEAT_RATE] & 1];          // 284B2-284B8
  m[MR_FAST_SCROLL_REQ] = 0;                                            // 284BB STZ $18
}
