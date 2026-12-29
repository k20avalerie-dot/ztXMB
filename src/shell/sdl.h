/* The menu in a window of its own, for systems without Wayland (macOS). */
#ifndef ZRN_XMB_SDL_H
#define ZRN_XMB_SDL_H
#include <stdbool.h>
int sdl_run(bool boot, bool windowed);
#endif
