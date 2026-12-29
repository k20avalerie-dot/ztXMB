/* Small 2D layer over GLES2: textured and coloured quads, premultiplied. */
#ifndef ZRN_XMB_GFX_H
#define ZRN_XMB_GFX_H
#include <EGL/egl.h>
#include <GLES2/gl2.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct { GLuint id; int w, h; } Tex;
typedef struct { float r, g, b, a; } Color; /* straight alpha */

#ifndef __APPLE__
/* Makes a context, desktop OpenGL if possible, and binds its API. surface is
 * EGL_WINDOW_BIT or EGL_PBUFFER_BIT. The same entry points (libGLESv2) serve both. */
EGLContext gfx_context(EGLDisplay d, EGLint surface, EGLConfig *conf);
#else
bool gfx_offscreen(int w, int h);     /* a context that draws into a texture, for tests */
#endif

#define WHITE(alpha) ((Color){1, 1, 1, (alpha)})
#define BLACK(alpha) ((Color){0, 0, 0, (alpha)})

bool gfx_init(void);
bool gfx_desktop(void);               /* OpenGL 4.2 core (macOS: 4.1) rather than OpenGL ES */
bool gfx_software(void);              /* no graphics chip behind it */
/* Another OpenGL 4.2 context, for work on another thread; nothing is shared.
 * Made on the main thread, used and dropped on the other. */
EGLContext gfx_second_context(void);
bool gfx_use_context(EGLContext c);
void gfx_drop_context(EGLContext c);
void gfx_set_target(unsigned framebuffer); /* in place of the window */
void gfx_restore(void);      /* after foreign drawing: our GL state, the window */
void gfx_begin(int w, int h);
void gfx_flush(void);
void gfx_dirty(void);
void gfx_tex(const Tex *t, float x, float y, float w, float h, Color c);
/* uv: left, top, right, bottom */
void gfx_tex_uv(const Tex *t, float x, float y, float w, float h, const float uv[4], Color c);
/* Turned clockwise by angle (radians) around its centre; NULL is plain white. */
void gfx_tex_turned(const Tex *t, float cx, float cy, float w, float h, float angle, Color c);
void gfx_view(float x, float y);  /* offset of everything drawn next */
void gfx_rect(float x, float y, float w, float h, Color c);
/* corner colours: top left, top right, bottom left, bottom right */
void gfx_grad(float x, float y, float w, float h, Color tl, Color tr, Color bl, Color br);

/* data: premultiplied, cairo ARGB32 byte order. */
Tex gfx_upload(const uint8_t *data, int w, int h, int stride, bool mipmap);
void gfx_free(Tex *t);
GLuint gfx_program(const char *vs, const char *fs, const char *const *attribs);

/* Three box blurs of one 8-bit channel, near enough to a gaussian. */
void blur_a8(uint8_t *px, int w, int h, int radius);
#endif
