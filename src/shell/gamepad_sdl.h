#ifndef ZRN_XMB_GAMEPAD_SDL_H
#define ZRN_XMB_GAMEPAD_SDL_H
#include <SDL3/SDL.h>
extern void (*gamepad_on_guide)(void); /* the PS or Xbox button, also when another program is in front */
void gamepad_event(const SDL_Event *e);
#endif
