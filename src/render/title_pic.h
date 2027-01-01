// title_pic.h -- the drawer of the title sequence and the credits: from the frame part CtFrameTitle (frame.h) alone. The
// machine that fills it is title_intro.c.
#ifndef CT_TITLE_PIC_H
#define CT_TITLE_PIC_H
#include "frame.h"

// Compose the latched frame into a w*h RGB888 buffer (the engine's 256x224 field frame buffer).
void CtTitleIntroRender(const CtFrameTitle* t, unsigned char* fb, int w, int h);
// The host's options (the host): the same latched frame drawn `w1` columns wide with the SNES's 256 at `x0` (the widescreen),
// at k x the pixels (the internal resolution), and -- given the previous frame's places `prev` -- at t/256 of the way
// from it (the frames between): the mode-7 matrix and its scroll are interpolated and the mode-7 layer is sampled at
// the sub-pixel, which is the pendulum's swing; sprites and the tiled modes keep their 1x pixel, and only mode 7 extends
// past the 256 columns (the tiled modes' maps wrap there: black, as a pillarbox). Output: RGB, (w1 * k) x (224 * k).
// Defined in title_intro_mods.c, which title_pic.c includes at its end.
void CtTitleIntroRenderEx(const CtFrameTitle* t, const CtFrameTitleMove* prev, int t256, unsigned char* out,
                          int w1, int x0, int k);
// ...in a picture taller than the 224 lines (a host mod, the display's picture): `top` lines above and `bottom` below them,
// the game's lines from row top * k. Past the top and bottom only mode 7's plane goes on (each line takes its nearest
// line's registers; no sprite); the tiled modes leave them black. Output: (w1 * k) x ((224 + top + bottom) * k).
void CtTitleIntroRenderTall(const CtFrameTitle* t, const CtFrameTitleMove* prev, int t256, unsigned char* out,
                            int w1, int x0, int k, int top, int bottom);

#endif
