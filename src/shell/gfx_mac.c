/* OpenGL contexts on macOS: CGL in place of EGL. The window's own context is
 * made by SDL (sdl.c). */
#include "gfx.h"
#include <OpenGL/OpenGL.h>
#include <dlfcn.h>

void (*eglGetProcAddress(const char *name))(void)
{
    return (void (*)(void))dlsym(RTLD_DEFAULT, name);
}

/* Of the same kind as the current one; nothing is shared. */
EGLContext gfx_second_context(void)
{
    CGLContextObj now = CGLGetCurrentContext(), c = NULL;
    if (!now || CGLCreateContext(CGLGetPixelFormat(now), NULL, &c) != kCGLNoError)
        return EGL_NO_CONTEXT;
    return c;
}

bool gfx_use_context(EGLContext c) { return CGLSetCurrentContext(c) == kCGLNoError; }

void gfx_drop_context(EGLContext c)
{
    CGLSetCurrentContext(NULL);
    CGLDestroyContext(c);
}

bool gfx_offscreen(int w, int h)
{
    const CGLPixelFormatAttribute want[] = {
        kCGLPFAOpenGLProfile, (CGLPixelFormatAttribute)kCGLOGLPVersion_GL4_Core, kCGLPFAAccelerated,
        kCGLPFAColorSize, 24, kCGLPFAAlphaSize, 8, 0};
    CGLPixelFormatObj format = NULL;
    CGLContextObj c = NULL;
    GLint n = 0;
    if (CGLChoosePixelFormat(want, &format, &n) != kCGLNoError || !format)
        return false;
    CGLError e = CGLCreateContext(format, NULL, &c);
    CGLDestroyPixelFormat(format);
    if (e != kCGLNoError || CGLSetCurrentContext(c) != kCGLNoError)
        return false;
    GLuint fb, tex;
    glGenTextures(1, &tex);
    glBindTexture(GL_TEXTURE_2D, tex);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, w, h, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR);
    glGenFramebuffers(1, &fb);
    glBindFramebuffer(GL_FRAMEBUFFER, fb);
    glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex, 0);
    gfx_set_target(fb);
    return glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE;
}
