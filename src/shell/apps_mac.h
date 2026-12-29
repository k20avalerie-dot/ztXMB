/* Applications of the Mac and games of Steam, in place of .desktop files. */
#ifndef ZRN_XMB_APPS_MAC_H
#define ZRN_XMB_APPS_MAC_H
#include <cairo.h>
#include <glib.h>
void apps_mac_scan(GPtrArray *out);                      /* adds DesktopApp*; on a worker */
cairo_surface_t *apps_mac_icon(const char *app, int px); /* as in the Finder; on a worker */
#endif
