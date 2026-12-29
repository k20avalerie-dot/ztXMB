#pragma once

#include <cstdarg>
#include <cstdio>
#include <cstdlib>

#define SDL_LOG_CATEGORY_APPLICATION 0
#define SDL_LOG_CATEGORY_RENDER 1

inline const char *SDL_getenv(const char *name)
{
    return std::getenv(name);
}

inline void SDL_Log(const char *fmt, ...)
{
    std::va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
    va_end(ap);
}

inline void SDL_LogWarn(int, const char *fmt, ...)
{
    std::fputs("ps3vis warn: ", stderr);
    std::va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
    va_end(ap);
}

inline void SDL_LogError(int, const char *fmt, ...)
{
    std::fputs("ps3vis error: ", stderr);
    std::va_list ap;
    va_start(ap, fmt);
    std::vfprintf(stderr, fmt, ap);
    std::fputc('\n', stderr);
    va_end(ap);
}
