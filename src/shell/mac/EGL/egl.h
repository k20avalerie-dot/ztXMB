/* macOS has no EGL. The shell needs little of it: a type for contexts and a way
 * to look up functions. Contexts are CGL's, see gfx_mac.c. */
#ifndef ZRN_MAC_EGL_H
#define ZRN_MAC_EGL_H
#ifdef __cplusplus
extern "C" {
#endif
typedef void *EGLContext;
#define EGL_NO_CONTEXT ((EGLContext)0)
void (*eglGetProcAddress(const char *name))(void);
#ifdef __cplusplus
}
#endif
#endif
