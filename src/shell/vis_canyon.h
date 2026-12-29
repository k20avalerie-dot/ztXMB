/* PS3 "canyon" music visualizer (ported from ps3-visualiser): C interface.
 * Needs a current OpenGL 3.3+ core context and dev_flash/vsh/resource/qgl/canyon.qrc. */
#ifndef ZRN_XMB_VIS_CANYON_H
#define ZRN_XMB_VIS_CANYON_H
#include <stdbool.h>
#ifdef __cplusplus
extern "C" {
#endif

/* Returns true if canyon.qrc was loaded and GL resources initialized. */
bool vis_canyon_init(void);
/* True once initialized successfully (even if audio capture is unavailable). */
bool vis_canyon_ready(void);
/* True if init was attempted and failed (avoid retrying every frame). */
bool vis_canyon_failed(void);
/* Starts or stops PipeWire monitor capture (called when entering/leaving Canyon mode). */
void vis_canyon_audio_active(bool active);
/* Presets loaded from canyon.qrc. */
int vis_canyon_preset_count(void);
const char *vis_canyon_preset_name(int index);
int vis_canyon_preset_current(void);
void vis_canyon_set_preset(const char *name);
/* Advances simulation by dt seconds and draws into a w x h texture (bottom-up).
 * Returns 0 on failure. Leaves its own GL state behind (caller should gfx_restore()). */
unsigned vis_canyon_draw(int w, int h, double dt);

/* PS3 "earth" (Gaia) music visualizer (ported from ps3-visualiser).
 * Needs a current OpenGL 3.3+ core context and dev_flash/vsh/resource/qgl/earth.qrc. */
bool vis_earth_init(void);
bool vis_earth_ready(void);
bool vis_earth_failed(void);
int vis_earth_preset_count(void);
const char *vis_earth_preset_name(int index);
void vis_earth_set_preset(const char *name);
unsigned vis_earth_draw(int w, int h, double dt);

#ifdef __cplusplus
}
#endif
#endif
