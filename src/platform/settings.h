// settings.h - the player's options for Belthasar: what the F1 overlay edits and ct_settings.ini keeps.
//
// The options are the host's (window, picture, sound volume, controls, how strictly the SNES's timing is kept); the
// game's own settings (battle speed, the Config screen's button map, Stereo/Mono) stay in the game's SRAM as on the
// cartridge. The defaults are the vanilla game, so a missing or partial file changes nothing.
//
// Note: headless runs never read the file (CtSettingsLoad's `interactive` = 0: --selftest, CT_NOPACE, a dummy video
// driver), so the regression suite does not depend on a player's ct_settings.ini. CT_SETTINGS=<path> loads a file
// explicitly, headless or not.
#ifndef CT_SETTINGS_H
#define CT_SETTINGS_H
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif

// the SNES controller's twelve buttons, in the order the bindings are kept and shown
enum {
  CT_BTN_UP, CT_BTN_DOWN, CT_BTN_LEFT, CT_BTN_RIGHT,
  CT_BTN_A, CT_BTN_B, CT_BTN_X, CT_BTN_Y, CT_BTN_L, CT_BTN_R, CT_BTN_SELECT, CT_BTN_START,
  CT_BTN_COUNT
};
#define CT_BIND_KEYS 2          // keyboard keys per button (SDL scancodes; 0 = none)

enum { CT_SCALE_FIT = 0, CT_SCALE_INTEGER = 1, CT_SCALE_STRETCH = 2,
       CT_SCALE_OVERSCAN = 3 };   // a mod: the integer factor that fills the height, the edges the boxes never use cut (the host)
enum { CT_ASPECT_PIXEL = 0, CT_ASPECT_4_3 = 1 };          // 256x224 square pixels (8:7) / a 4:3 television
enum { CT_SYNC_FRAME_PERFECT = 0, CT_SYNC_FREE = 1 };
enum { CT_WIDE_OFF = 0, CT_WIDE_16_9 = 1, CT_WIDE_16_10 = 2, CT_WIDE_21_9 = 3,
       CT_WIDE_DISPLAY = 4 };  // the display's: W x H SNES pixels from the screen (k = floor(height / 224), H = height / k,
                               //   W = width / k), shown at k with no border; the field's lines past the 224 drawn from the
                               //   map (R2, field_tall.c fieldTallRows), the rest's black

typedef struct CtSettings {
  // video
  int fullscreen;               // 0 window, 1 desktop fullscreen
  int windowScale;              // the window's starting size, x the 256x224 picture
  int scaleMode;                // CT_SCALE_*
  int aspect;                   // CT_ASPECT_*
  int linearFilter;             // 0 nearest (sharp pixels), 1 linear (smooth)
  int renderScale;              // the internal picture, x 256x224 (1..4): the field's sub-pixel positions (motion.h)
  int interpolate;              // the frames between: the field drawn at the screen's rate between two 60 Hz frames
  int widescreen;               // CT_WIDE_*: the field's picture wider than the SNES's 256 (the rest pillarboxed)
  int wideSteamMargins;         // a mod: past a room's edge, the Steam release's margins from the player's ct_wide.dat
                                //   (tools/steam_wide.py, widext.h); off = the sides as above
  int tallEdgeBlack;            // a mod, with the display's picture: past a room's top or bottom its extra lines are black;
                                //   0 (the default) = what the widescreen's sides show past a room's edge
  int fillBottomLines;          // a mod: the field's and the fights' bottom 13 lines (211-223), which the ROM's V-IRQ
                                //   blanks to upload VRAM, drawn like the rest; off = black, as on the SNES
  int noSpriteLimits;           // a mod: every sprite of a line drawn, past the PPU's 32 sprites / 34 slivers (obj_limits.h);
                                //   off = the pieces the SNES drops go missing, as on the cartridge
  int sceneAdjust;              // a mod, with the widescreen: art direction for the wide picture -- new art past the edge of
                                //   a scene drawn for 256 columns (scene_art.h), Magus's castle's sky drawn higher
  char artPack[64];             // a mod: the art pack shown in place of the game's own art, a folder of packs/ (artpack.h);
                                //   "" = the game's art
  int vsync;
  int displaySync;              // a mod: with VSync on a screen of about 60 Hz, the game's frames follow the screen's refresh
                                //   (one frame a refresh; the game and its sound run at the screen's exact rate, a fraction of
                                //   a percent off 60) and not the host's own 60 Hz clock, which a screen a little faster or
                                //   slower turns into a repeated or dropped frame now and then; off = the own clock
  int backend;                  // present.h CT_BACKEND_*: SDL_Renderer / OpenGL / Vulkan (next start)
  char renderDriver[32];        // SDL_Renderer driver ("" = SDL's choice; "direct3d", "direct3d11", "opengl", "software")
  // sound
  int volume;                   // 0..100, the host's output gain
  int mute;
  int keepMusic;                // a mod: sound effects no longer take two of the song's eight voices (sound/keep_music.h);
                                //   off = the SNES's: the bass, or whatever plays there, falls silent under an effect
  // controls
  int keys[CT_BTN_COUNT][CT_BIND_KEYS];   // SDL_Scancode per button
  int pad[CT_BTN_COUNT];                  // SDL_GameControllerButton per button (-1 = none)
  int padStick;                 // the left stick also drives the d-pad
  int eraseOnePad;              // a mod: on the load list, Select + Start held one second on the one controller ask "Erase
                                //   old save?" with the hand on No; off = controller 2 alone does, as on the cartridge
  // the on-screen virtual gamepad (touchpad.h): a host option, on by default on Android only
  int touchPad;                 // shown while no controller is connected
  int touchOpacity;             // 10..100 (%)
  int touchScale;               // 50..150 (%), the controls' size
  // how the game keeps the SNES's timing
  int sync;                     // CT_SYNC_*
  int instantUploads;           // a mod: a song's (or a sound set's) upload to the sound processor costs no frames --
                                //   the game goes on while it lands (the free sync mode has it too); off = the SNES's
} CtSettings;

CtSettings* CtSettingsGet(void);                 // the live options (defaults until CtSettingsLoad)
void        CtSettingsDefaults(CtSettings* s);
// Reads the file (CT_SETTINGS, else ct_settings.ini next to the executable) when `interactive`; returns 1 if a file
// was read. A headless run keeps the defaults.
int         CtSettingsLoad(int interactive);
int         CtSettingsSet(const char* assign);   // "section.key=value", read as the file's line is; 0 = not of that form
int         CtSettingsSave(void);                // writes the file it loaded from (or the default path); 1 = written
// The options window writes what the player changes while it is open: a phone may end the process then, with no close. `Keep`
// once a frame writes an option that has rested CT_SETTINGS_REST_MS (a slider under a finger waits), at once when `leaving`.
enum { CT_SETTINGS_REST_MS = 300 };
typedef struct { CtSettings file, seen; uint32_t sinceMs; } CtSettingsKept;
void        CtSettingsKeepBegin(CtSettingsKept* k);
int         CtSettingsKeep(CtSettingsKept* k, uint32_t ms, int leaving);   // 1 = the file was written
const char* CtSettingsPath(void);
const char* CtSettingsButtonName(int btn);        // "Up" .. "Start"
// "Ignore the SNES's limits" (the overlay's switch): the free sync, the instant uploads, the music that keeps its voices, the
// bottom lines and no sprite limits together. It is no option of its own: the five are what the file keeps. 0 = none is on, 1 = some, 2 = all.
int         CtSettingsSnesLimitsIgnored(const CtSettings* s);
void        CtSettingsIgnoreSnesLimits(CtSettings* s, int on);
#ifdef __cplusplus
}
#endif
#endif
