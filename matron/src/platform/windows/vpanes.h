// the virtual arc, keyboard and crow windows (sdl_window.cc has the grid). all of it runs on
// the window thread
#pragma once

#include <SDL2/SDL.h>

#include "device_skin.h"

// once, before the window loop
void vpanes_init(void);
// open or close the window of button SKIN_ARC, SKIN_KEYS or SKIN_CROW, placed by main_window
void vpanes_toggle(int button, SDL_Window *main_window, double scale);
// true: the event was for one of these windows
bool vpanes_handle(const SDL_Event &ev);
// draw the open ones again (the style changed)
void vpanes_redraw(void);
// which buttons are lit
void vpanes_lit(skin_state_t *skin);
// the Rack module "Noodles Arc": it wants the arc (or no longer), turns it, pushes it
void vpanes_arc_rack(bool wanted);
void vpanes_arc_turn(int ring, int ticks);
void vpanes_arc_push(int ring, bool down);
// HARD went on or off; and the hardware's arc lit something (any thread)
void vpanes_hw(void);
void vpanes_arc_changed(void);
