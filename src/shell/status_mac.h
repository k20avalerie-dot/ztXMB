#ifndef ZRN_XMB_STATUS_MAC_H
#define ZRN_XMB_STATUS_MAC_H
#include "status.h"
/* Strings are the caller's; NULL: not known. */
char *mac_version(void);
char *mac_model(void);
char *mac_processor(void);
bool mac_memory(guint64 *free_, guint64 *total);
long mac_uptime(void);   /* seconds; < 0: not known */
#endif
