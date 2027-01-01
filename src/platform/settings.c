// settings.c - see settings.h. A plain INI: `[section]` lines and `key=value` lines; keys and buttons by SDL's own
// names (SDL_GetScancodeName / SDL_GameControllerGetStringForButton), so the file stays readable and editable by hand.
#include "settings.h"
#include "save_repair.h"
#include "SDL.h"
#include <stdarg.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static CtSettings g_set;
static int g_setInit;
static char g_path[1024];

static const char* const BTN_NAME[CT_BTN_COUNT] = {
  "Up", "Down", "Left", "Right", "A", "B", "X", "Y", "L", "R", "Select", "Start"
};
static const char* const BTN_KEY[CT_BTN_COUNT] = {     // the INI key stem
  "up", "down", "left", "right", "a", "b", "x", "y", "l", "r", "select", "start"
};
const char* CtSettingsButtonName(int btn) { return (btn >= 0 && btn < CT_BTN_COUNT) ? BTN_NAME[btn] : "?"; }

// ---- the options: a row each, in the file's order (the buttons' own lines follow the controls' rows) ----
// A new option is its field in settings.h, its row here and its line in the F1 overlay (overlay.cpp).
#if defined(__ANDROID__) || defined(__SWITCH__)
enum { WHOLE_SCREEN = 1 };                             // a phone, the TV or the handheld screen
#else
enum { WHOLE_SCREEN = 0 };
#endif
#ifdef __ANDROID__
enum { FINGERS = 1 };                                  // the fingers as the pad
#else
enum { FINGERS = 0 };
#endif
typedef struct Option {
  const char* section, * key;
  size_t at;                                           // its field: an int, or for TEXT a string of `hi` bytes
  enum { SWITCH, NUMBER, CHOICE, TEXT } kind;
  int first;                                           // the value with no file
  int lo, hi;                                          // NUMBER: its limits
  const char* choices[6];                              // CHOICE: the word of each value, 0 up; any other word is value 0
} Option;
#define AT(field) offsetof(CtSettings, field)
#define TEXT_AT(field) AT(field), TEXT, 0, 0, (int)sizeof ((CtSettings*)0)->field
static const Option OPTIONS[] = {
  { "video", "backend",                 AT(backend), CHOICE, 0, 0, 0, { "sdl", "opengl", "vulkan" } },
  { "video", "fullscreen",              AT(fullscreen), SWITCH, WHOLE_SCREEN },
  { "video", "window_scale",            AT(windowScale), NUMBER, 2, 1, 8 },
  { "video", "scale",                   AT(scaleMode), CHOICE, CT_SCALE_FIT, 0, 0, { "fit", "integer", "stretch", "overscan" } },
  { "video", "aspect",                  AT(aspect), CHOICE, CT_ASPECT_PIXEL, 0, 0, { "pixel", "4:3" } },
  { "video", "filter",                  AT(linearFilter), CHOICE, 0, 0, 0, { "nearest", "linear" } },
  { "video", "widescreen",              AT(widescreen), CHOICE, CT_WIDE_OFF, 0, 0, { "off", "16:9", "16:10", "21:9", "display" } },
  { "video", "steam_margins",           AT(wideSteamMargins), SWITCH, 0 },
  { "video", "extra_lines_past_edge",   AT(tallEdgeBlack), CHOICE, 0, 0, 0, { "sides", "black" } },
  { "video", "fill_bottom_lines",       AT(fillBottomLines), SWITCH, 0 },
  { "video", "no_sprite_limits",        AT(noSpriteLimits), SWITCH, 0 },
  { "video", "scene_adjustments",       AT(sceneAdjust), SWITCH, 0 },
  { "video", "render_scale",            AT(renderScale), NUMBER, 1, 1, 4 },
  { "video", "interpolation",           AT(interpolate), SWITCH, 0 },
  { "video", "art_pack",                TEXT_AT(artPack) },
  { "video", "vsync",                   AT(vsync), SWITCH, 1 },
  { "video", "display_sync",            AT(displaySync), SWITCH, 0 },
  { "video", "render_driver",           TEXT_AT(renderDriver) },
  { "sound", "volume",                  AT(volume), NUMBER, 100, 0, 100 },
  { "sound", "mute",                    AT(mute), SWITCH, 0 },
  { "sound", "music_keeps_voices",      AT(keepMusic), SWITCH, 0 },
  { "controls", "pad_stick",            AT(padStick), SWITCH, 1 },
  { "controls", "erase_save_one_controller", AT(eraseOnePad), SWITCH, 0 },
  { "touch", "virtual_pad",             AT(touchPad), SWITCH, FINGERS },
  { "touch", "opacity",                 AT(touchOpacity), NUMBER, 45, 10, 100 },
  { "touch", "size",                    AT(touchScale), NUMBER, 100, 50, 150 },
  { "timing", "sync",                   AT(sync), CHOICE, CT_SYNC_FRAME_PERFECT, 0, 0, { "frame_perfect", "free" } },
  { "timing", "instant_sound_uploads",  AT(instantUploads), SWITCH, 0 },
};
#undef AT
#undef TEXT_AT
enum { N_OPTIONS = sizeof OPTIONS / sizeof OPTIONS[0] };
static int* intOf(CtSettings* s, const Option* o) { return (int*)((char*)s + o->at); }
static char* textOf(CtSettings* s, const Option* o) { return (char*)s + o->at; }

static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
static void optionRead(CtSettings* s, const Option* o, const char* val) {
  const int iv = atoi(val);
  switch (o->kind) {
    case SWITCH: *intOf(s, o) = iv != 0; break;
    case NUMBER: *intOf(s, o) = clampi(iv, o->lo, o->hi); break;
    case CHOICE: *intOf(s, o) = 0;
                 for (int i = 0; i < 6 && o->choices[i]; i++) if (!strcmp(val, o->choices[i])) *intOf(s, o) = i;
                 break;
    case TEXT:   snprintf(textOf(s, o), (size_t)o->hi, "%s", val); break;
  }
}

void CtSettingsDefaults(CtSettings* s) {
  memset(s, 0, sizeof *s);
  for (int i = 0; i < N_OPTIONS; i++) if (OPTIONS[i].kind != TEXT) *intOf(s, &OPTIONS[i]) = OPTIONS[i].first;
  // the default keyboard (field_pad.c fieldKeyPad): the arrows; A = Z, B = X, X = A, Y = S, L = D, R = C,
  // Select = Backspace, Start = Enter (and the keypad's Enter)
  static const int k0[CT_BTN_COUNT] = {
    SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT,
    SDL_SCANCODE_Z, SDL_SCANCODE_X, SDL_SCANCODE_A, SDL_SCANCODE_S, SDL_SCANCODE_D, SDL_SCANCODE_C,
    SDL_SCANCODE_BACKSPACE, SDL_SCANCODE_RETURN };
  for (int b = 0; b < CT_BTN_COUNT; b++) { s->keys[b][0] = k0[b]; s->keys[b][1] = 0; }
  s->keys[CT_BTN_START][1] = SDL_SCANCODE_KP_ENTER;
  // a controller by position, as the SNES pad's face buttons sit: bottom = B, right = A, left = Y, top = X
  static const int p0[CT_BTN_COUNT] = {
    SDL_CONTROLLER_BUTTON_DPAD_UP, SDL_CONTROLLER_BUTTON_DPAD_DOWN, SDL_CONTROLLER_BUTTON_DPAD_LEFT,
    SDL_CONTROLLER_BUTTON_DPAD_RIGHT,
    SDL_CONTROLLER_BUTTON_B, SDL_CONTROLLER_BUTTON_A, SDL_CONTROLLER_BUTTON_Y, SDL_CONTROLLER_BUTTON_X,
    SDL_CONTROLLER_BUTTON_LEFTSHOULDER, SDL_CONTROLLER_BUTTON_RIGHTSHOULDER,
    SDL_CONTROLLER_BUTTON_BACK, SDL_CONTROLLER_BUTTON_START };
  for (int b = 0; b < CT_BTN_COUNT; b++) s->pad[b] = p0[b];
}

int CtSettingsSnesLimitsIgnored(const CtSettings* s) {
  const int n = (s->sync == CT_SYNC_FREE) + (s->sync == CT_SYNC_FREE || s->instantUploads) + (s->fillBottomLines != 0) +
                (s->noSpriteLimits != 0) + (s->keepMusic != 0);   // (the free sync has the instant uploads)
  return n == 5 ? 2 : n != 0;
}
void CtSettingsIgnoreSnesLimits(CtSettings* s, int on) {
  s->sync = on ? CT_SYNC_FREE : CT_SYNC_FRAME_PERFECT;
  s->instantUploads = s->fillBottomLines = s->noSpriteLimits = s->keepMusic = on != 0;
}

CtSettings* CtSettingsGet(void) {
  if (!g_setInit) { CtSettingsDefaults(&g_set); g_setInit = 1; }
  return &g_set;
}

const char* CtSettingsPath(void) {
  if (!g_path[0]) {
    const char* e = getenv("CT_SETTINGS");
    if (e && *e) snprintf(g_path, sizeof g_path, "%s", e);
    else {
      char* base = SDL_GetBasePath();                  // the executable's folder: the file travels with the game
      snprintf(g_path, sizeof g_path, "%sct_settings.ini", base ? base : "");
      SDL_free(base);
    }
  }
  return g_path;
}

static char* trim(char* p) {
  while (*p == ' ' || *p == '\t') p++;
  char* e = p + strlen(p);
  while (e > p && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n')) *--e = 0;
  return p;
}
static void setKey(CtSettings* s, const char* sec, const char* key, const char* val) {
  for (int i = 0; i < N_OPTIONS; i++)
    if (!strcmp(sec, OPTIONS[i].section) && !strcmp(key, OPTIONS[i].key)) { optionRead(s, &OPTIONS[i], val); return; }
  if (strcmp(sec, "controls")) return;                 // (an option of another version)
  for (int b = 0; b < CT_BTN_COUNT; b++) {
    char k1[32], k2[32], kp[32];
    snprintf(k1, sizeof k1, "key_%s", BTN_KEY[b]); snprintf(k2, sizeof k2, "key2_%s", BTN_KEY[b]);
    snprintf(kp, sizeof kp, "pad_%s", BTN_KEY[b]);
    if (!strcmp(key, k1)) s->keys[b][0] = *val ? (int)SDL_GetScancodeFromName(val) : 0;
    else if (!strcmp(key, k2)) s->keys[b][1] = *val ? (int)SDL_GetScancodeFromName(val) : 0;
    else if (!strcmp(key, kp)) s->pad[b] = *val ? (int)SDL_GameControllerGetButtonFromString(val) : -1;
  }
}

int CtSettingsSet(const char* assign) {
  char sec[32], key[64], val[256] = "";
  if (!assign || sscanf(assign, "%31[^.].%63[^=]=%255[^\n]", sec, key, val) < 2) return 0;
  setKey(CtSettingsGet(), sec, key, val);
  return 1;
}

int CtSettingsLoad(int interactive) {
  CtSettings* s = CtSettingsGet();
  const char* e = getenv("CT_SETTINGS");
  if (!interactive && !(e && *e)) return 0;            // headless: the defaults, whatever a player saved
  FILE* f = fopen(CtSettingsPath(), "r");
  if (!f) return 0;
  char line[512], sec[32] = "";
  while (fgets(line, sizeof line, f)) {
    char* p = trim(line);
    if (!*p || *p == ';' || *p == '#') continue;
    if (*p == '[') { char* q = strchr(p, ']'); if (q) { *q = 0; snprintf(sec, sizeof sec, "%s", p + 1); } continue; }
    char* eq = strchr(p, '=');
    if (!eq) continue;
    *eq = 0;
    setKey(s, sec, trim(p), trim(eq + 1));
  }
  fclose(f);
  return 1;
}

typedef struct { char s[16384]; int n; } Text;           // the file being made (n past its end = it did not fit)
static void put(Text* t, const char* fmt, ...) {
  if (t->n >= (int)sizeof t->s) return;
  va_list a; va_start(a, fmt);
  const int n = vsnprintf(t->s + t->n, sizeof t->s - (size_t)t->n, fmt, a);
  va_end(a);
  t->n = n < 0 ? (int)sizeof t->s : t->n + n;
}

static void putButtons(Text* t, const CtSettings* s) {
  for (int b = 0; b < CT_BTN_COUNT; b++) {
    put(t, "key_%s=%s\n", BTN_KEY[b], s->keys[b][0] ? SDL_GetScancodeName((SDL_Scancode)s->keys[b][0]) : "");
    put(t, "key2_%s=%s\n", BTN_KEY[b], s->keys[b][1] ? SDL_GetScancodeName((SDL_Scancode)s->keys[b][1]) : "");
    const char* pn = s->pad[b] >= 0 ? SDL_GameControllerGetStringForButton((SDL_GameControllerButton)s->pad[b]) : NULL;
    put(t, "pad_%s=%s\n", BTN_KEY[b], pn ? pn : "");
  }
}

// Put in place whole (CtSaveRepairSwapIn), as a save is: a process killed on the way leaves the file it had.
int CtSettingsSave(void) {
  CtSettings* s = CtSettingsGet();
  Text t = { { 0 }, 0 };
  put(&t, "; Belthasar -- options. Edited by the F1 overlay; safe to edit by hand.\n");
  for (int i = 0; i < N_OPTIONS; i++) {
    const Option* o = &OPTIONS[i];
    if (!i || strcmp(o->section, o[-1].section)) put(&t, "\n[%s]\n", o->section);
    if (o->kind == TEXT) put(&t, "%s=%s\n", o->key, textOf(s, o));
    else if (o->kind == CHOICE) {
      const int v = *intOf(s, o);
      put(&t, "%s=%s\n", o->key, v >= 0 && v < 6 && o->choices[v] ? o->choices[v] : o->choices[0]);
    } else put(&t, "%s=%d\n", o->key, *intOf(s, o));
    if (!strcmp(o->section, "controls") && (i + 1 == N_OPTIONS || strcmp(o[1].section, "controls"))) putButtons(&t, s);
  }
  return t.n < (int)sizeof t.s && CtSaveRepairSwapIn(CtSettingsPath(), (const uint8_t*)t.s, t.n);
}

void CtSettingsKeepBegin(CtSettingsKept* k) { k->file = k->seen = *CtSettingsGet(); k->sinceMs = 0; }

int CtSettingsKeep(CtSettingsKept* k, uint32_t ms, int leaving) {
  const CtSettings* s = CtSettingsGet();
  if (memcmp(s, &k->seen, sizeof *s)) { k->seen = *s; k->sinceMs = ms; }
  if (!memcmp(s, &k->file, sizeof *s)) return 0;
  if (!leaving && ms - k->sinceMs < CT_SETTINGS_REST_MS) return 0;
  k->file = *s;
  return CtSettingsSave();
}
