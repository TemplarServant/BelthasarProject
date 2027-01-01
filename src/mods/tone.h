// tone.h - how a pixel in colours of its own follows the game's palette (the art packs, a mod: hdraster.c the figures, artmap.c
// the scenery).
#ifndef CT_TONE_H
#define CT_TONE_H
#include <stdint.h>

// A palette's change, for a picture in colours of its own. A pixel follows one of the palette's colours and stays as far from
// it as the artist put it, times what the change left of that colour: s of it after a fade to s of the light, 1 - w after
// one of w to white. So a change of the whole palette alike comes out as if the picture were in it, black gives black and white
// white, whatever the pixel's colour; the followed colour itself comes out exact.
enum { CT_TONE_ONE = 4096, CT_TONE_DARK = 128, CT_TONE_WHITE = 3 * 255 };
// `is` / `was`, a colour's light now and then. The game's colours go in steps of 8, so a dark one tells little of a fade: the
// whole palette's share fills it up.
static inline int CtToneLeft(int is, int was, int isAll, int wasAll) {
  if (was >= CT_TONE_DARK) return is * CT_TONE_ONE / was;
  const int all = isAll < wasAll ? isAll * CT_TONE_ONE / wasAll : CT_TONE_ONE;
  return (is * CT_TONE_ONE + (CT_TONE_DARK - was) * all) / CT_TONE_DARK;
}
// What the change from the 16 colours `was` to `is` leaves of the distance from each. The palette's colours are 1 to `last`; the rest are nobody's.
static inline void CtToneKeeps(uint16_t keep[16], const uint8_t* was, const uint8_t* is, int last) {
  int w[16] = { 0 }, n[16] = { 0 };                        // each colour's light, and [0] all of them
  for (int v = 1; v <= last; v++) {
    for (int z = 0; z < 3; z++) { w[v] += was[v * 3 + z]; n[v] += is[v * 3 + z]; }
    w[0] += w[v]; n[0] += n[v];
  }
  for (int v = 0; v < 16; v++) {
    const int all = last * CT_TONE_WHITE, a = v > last || !v ? CT_TONE_ONE : CtToneLeft(n[v], w[v], n[0], w[0]);
    const int b = v > last || !v ? CT_TONE_ONE : CtToneLeft(CT_TONE_WHITE - n[v], CT_TONE_WHITE - w[v], all - n[0], all - w[0]);
    keep[v] = (uint16_t)(a < b ? a < CT_TONE_ONE ? a : CT_TONE_ONE : b < CT_TONE_ONE ? b : CT_TONE_ONE);
  }
}
static inline int CtTone(int c, int was, int is, int keep) {
  const int d = (c - was) * keep, v = is + (d < 0 ? d - CT_TONE_ONE / 2 : d + CT_TONE_ONE / 2) / CT_TONE_ONE;
  return v < 0 ? 0 : v > 255 ? 255 : v;
}
#endif
