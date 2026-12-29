/* The moving background: gradient, ribbon, glare, sparkles. */
#ifndef ZRN_XMB_WAVE_H
#define ZRN_XMB_WAVE_H
#include "gfx.h"

typedef struct {
    const Tex *day, *night;  /* gradients of the month from the assets, or NULL */
    float night_mix;         /* 0 day .. 1 night */
    double month;            /* wave_month() */
    float hour;              /* 0..24, chooses the ribbon's presets */
    bool own_colour;         /* base instead of the month's gradients */
    Color base;              /* used when there are no gradients */
    float level;             /* brightness of base for the hour */
    const Tex *picture;      /* a wallpaper instead of all of it, or NULL */
    bool canyon;             /* PS3 canyon music visualizer instead of the wave */
    bool earth;              /* PS3 Earth (Gaia) music visualizer instead of the wave */
    float alpha;             /* opacity over a running app, 1 = none there */
    float fade;              /* 0 black .. 1, at start-up */
    float start[2];          /* 0..1: presets gameboot2 and gameboot3 */
    bool booting;            /* start-up: boot[] replaces fade */
    float boot[2];           /* 0..1: coldboot1 to coldboot2, then to the hour */
} WaveLook;

/* Gets the background ready. When its shaders have to be compiled first, which
 * takes seconds, that is done on other threads; now waits for them. */
void wave_prepare(const WaveLook *look, bool now);
bool wave_ready(void);                /* until then it is black */
bool wave_busy(void);                 /* those threads still run */
void wave_step(double dt);
void wave_draw(int w, int h, double t, const WaveLook *look);
double wave_month(int month, int day);
Color wave_month_colour(int month);          /* 0 = January */
float wave_day_level(int hour, int minute);
/* How much of the night gradient shows at an hour of the day. */
float wave_night_mix(float hour);
#endif
