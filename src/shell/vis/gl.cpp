#include "gl.h"
#include "vis_shim.h"

#ifdef __APPLE__
#include <dlfcn.h>
static void *getProc(const char *name) { return dlsym(RTLD_DEFAULT, name); }
#else
#include <EGL/egl.h>
#include <dlfcn.h>
static void *getProc(const char *name)
{
    void *p = reinterpret_cast<void *>(eglGetProcAddress(name));
    if (!p)
        p = dlsym(RTLD_DEFAULT, name);
    return p;
}
#endif

namespace visgl {
#define PS3VIS_GL_DEFINE(ret, name, ...) PFN_##name name = nullptr;
PS3VIS_GL_FUNCS(PS3VIS_GL_DEFINE)
#undef PS3VIS_GL_DEFINE
} // namespace visgl

namespace gl {

bool load()
{
    bool ok = true;
#define PS3VIS_GL_LOAD(ret, name, ...)                                       \
    visgl::name = reinterpret_cast<visgl::PFN_##name>(getProc(#name));       \
    if (!visgl::name) {                                                      \
        SDL_LogError(SDL_LOG_CATEGORY_APPLICATION, "missing GL function " #name); \
        ok = false;                                                          \
    }
    PS3VIS_GL_FUNCS(PS3VIS_GL_LOAD)
#undef PS3VIS_GL_LOAD
    return ok;
}

} // namespace gl
