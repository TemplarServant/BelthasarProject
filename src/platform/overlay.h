// overlay.h - the F1 options overlay (Dear ImGui over the game's picture). C interface; src/platform/overlay.cpp implements it
// when third_party/imgui is present (CT_HAVE_IMGUI), src/platform/overlay_stub.c otherwise (no overlay, F1 does nothing).
// The host runs it modal: the game stands still while it is open. The options it edits are settings.h's.
#ifndef CT_OVERLAY_H
#define CT_OVERLAY_H
#include "SDL.h"
#include "present.h"
#ifdef __cplusplus
extern "C" {
#endif

// What a frame of the overlay changed, for the host to apply.
enum {
  CT_OVL_VIDEO   = 1,   // picture options (scale, aspect, filter, vsync, fullscreen, window size)
  CT_OVL_CLOSE   = 2,   // the player closed the overlay
  CT_OVL_QUIT    = 4,   // the player asked to leave the game
  CT_OVL_RESTART = 8,   // an option that takes effect on the next start changed (the render driver)
  CT_OVL_RESET   = 16,  // the player asked for the console's RESET, and confirmed it
};

int  CtOverlayInit(CtPresenter* pr);                      // 1 = the overlay is available (on pr's backend)
void CtOverlayShutdown(void);
int  CtOverlayAvailable(void);
// The controller button that opens and closes the F1 overlay (the host, field_nmi.c): the Guide button, which a Switch
// pad lacks (its HOME belongs to the system), so there the right stick's click.
#ifdef __SWITCH__
#define CT_PAD_OPTIONS_BUTTON SDL_CONTROLLER_BUTTON_RIGHTSTICK
#else
#define CT_PAD_OPTIONS_BUTTON SDL_CONTROLLER_BUTTON_GUIDE
#endif
// 1 = the overlay consumed the event (a key being bound, typing in a widget): the host must not act on it.
int  CtOverlayProcessEvent(const SDL_Event* e);
// Build this frame's options window; returns CT_OVL_* flags.
int  CtOverlayFrame(void);
void CtOverlayRender(void);                               // draw it (after the host drew the game picture)
struct _SDL_GameController;
void CtOverlaySetPad(struct _SDL_GameController* pad);    // the player's controller (the only one it hears), or NULL
void CtOverlaySelectTab(int tab);                         // (CT_OVERLAY_SHOT) open on tab 0..3 next frame
// Over the picture the host just drew, outside the modal overlay: the virtual gamepad (touchpad.h) and lines of text in a
// box at the top; either may be NULL. One frame of ImGui for both.
struct CtTouchDraw;
void CtOverlayDraw(const struct CtTouchDraw* pad, const char* notice);
#ifdef __cplusplus
}
#endif
#endif
