/* Volume and output device of the Mac (CoreAudio), in place of wpctl. */
#ifndef ZRN_XMB_SOUND_MAC_H
#define ZRN_XMB_SOUND_MAC_H
#include <stdbool.h>
bool sound_mac_get(int *percent, bool *muted);  /* false: the device has no volume, as many screens */
void sound_mac_set(int percent);
void sound_mac_mute(bool on);
void sound_mac_outputs(void (*each)(int id, const char *name, bool current));
void sound_mac_choose(int id);
#endif
