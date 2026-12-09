/*
 * touch.h - on-screen controls for touch screens (phones and tablets).
 *
 * A D-pad on the left, one action button on the right, Start top right and a pause
 * button top left, drawn over the game in see-through white. They show
 * while playing on a touch screen and hide when a controller or the
 * keyboard is used; a touch brings them back.
 */
#ifndef HF_TOUCH_H
#define HF_TOUCH_H

#include <stdint.h>
#include <SDL.h>
#include "controls.h"

/* show_at_start: 1 on phones, where touch is the first way to play. */
void touch_init(int show_at_start);

/* Whether the game is being played (the controls show and work only then). */
void touch_set_playing(int playing);

/* Feed every SDL event here. Returns MENU_PAUSE when the pause button is
   touched, otherwise MENU_NONE. */
MenuAction touch_event(const SDL_Event *e);

/* Genesis buttons held by fingers (EMU_BTN_* bits). */
uint16_t touch_pad(void);

/* Draws the controls over the frame (called by video.c before present). */
void touch_draw(SDL_Renderer *r, int out_w, int out_h);

#endif
