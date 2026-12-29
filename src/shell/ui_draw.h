/* What the pages (pages_draw.c) use of the menu's drawing (ui_draw.c). */
#ifndef ZRN_XMB_UI_DRAW_H
#define ZRN_XMB_UI_DRAW_H
#include "gfx.h"
#include "ui_state.h"

typedef struct { float w, h, s, ox, oy; } View;  /* area, scale, margins around it */
extern View view;

void draw_hit(HitKind k, int i, float x, float y, float w, float h);
float draw_middle(float baseline, float px);     /* the centre of capitals */
float draw_glow(double since);
void draw_nine_patch(const Tex *t, float x, float y, float w, float h, float corner, Color c);
void draw_title(const char *title, const char *icon, float a);
void draw_bars(float a);                         /* veil and the two lines of a dialog */
/* The glyph or key of a button with its meaning; x as at 1920 pixels. */
void draw_hint(float x, Button b, const char *text, float a);
void draw_hint_at(float x, float y, Button b, const char *text, float a);
void draw_spinner(float cx, float cy, float size, float a);
#endif
