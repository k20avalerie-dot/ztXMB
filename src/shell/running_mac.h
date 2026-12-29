/* The program that was started from the menu and is still open: going back to it, ending it. */
#ifndef ZRN_XMB_RUNNING_MAC_H
#define ZRN_XMB_RUNNING_MAC_H
#include <stdbool.h>
void running_mac_init(void);
void running_mac_launched(const char *const *argv);
void running_mac_menu_front(void);      /* the menu has the keyboard again */
void running_mac_raise_menu(void);      /* from behind another program */
#endif
