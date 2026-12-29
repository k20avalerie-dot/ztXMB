/* MPRIS Now Playing client for the Music column.
 * Pushes track state and toast alerts through notify.h. */
#ifndef ZRN_XMB_NOWPLAYING_H
#define ZRN_XMB_NOWPLAYING_H
#include "ui.h"

void nowplaying_init(void);
void nowplaying_tick(void);
void nowplaying_add_items(Level *l);
bool nowplaying_is_playing(void);
void nowplaying_skip(int dir); /* dir > 0: Next track, dir < 0: Previous track */

#endif
