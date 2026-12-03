/*
 * interp.h - experimental 120 FPS mode.
 *
 * The game still runs exactly 60 times a second. After each game frame is
 * drawn, a second picture is drawn from the same video state with the
 * planes' scroll and the sprites' positions halfway back to the previous
 * frame. Shown in between, it doubles the motion rate on 120 Hz screens
 * without changing any game timing, animation frame or palette step.
 */
#ifndef HF_INTERP_H
#define HF_INTERP_H

#include <stdint.h>

/* Call after emu_load and the other ROM patches, before the code is
   recompiled. Adds three small hooks to the game's sprite builder, so each
   sprite piece can be traced back to the object that drew it, and starts
   drawing in-between frames. Returns 0 if the hooks can't be placed (an
   unknown ROM): then nothing is changed. */
int  interp_start(void);
void interp_stop(void);

/* Forget the previous frame (after a reset or a jump). */
void interp_reset(void);

/* The in-between frame for the latest game frame: it goes on screen before
   that frame. NULL when there is none (first frame, a camera cut, a screen
   shake, the display off): then the game frame is simply shown twice. */
const uint32_t *interp_frame(int *width, int *height, int *pitch_bytes);

/* Statistics for tests: how many frames got an in-between frame, and why
   the others didn't. */
typedef struct
{
  unsigned frames, made, snaps, shakes, other;
  unsigned art, regs, missing;    /* (counted in other) */
  unsigned groups_matched, pieces_moved, pieces_still;
  double   seconds;               /* CPU time spent on in-between frames */
} InterpStats;
void interp_stats(InterpStats *out);

#endif
