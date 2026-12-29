/* What wl.c is on Linux: window, input, frames. There is no compositor of ours,
 * so the menu never lies over another program; it is a program like the others. */
#include "sdl.h"
#include "app.h"
#include "apps.h"
#include "boot.h"
#include "gamepad.h"
#include "gamepad_sdl.h"
#include "games.h"
#include "media.h"
#include "settings.h"
#include "metrics.h"
#include "running_mac.h"
#include "scene.h"
#include "ui.h"
#include "wave.h"
#include <SDL3/SDL.h>
#include <glib-unix.h>
#include <signal.h>
#include <unistd.h>

static struct {
    SDL_Window *window;
    SDL_GLContext ctx;
    bool stop, hidden, away;
    unsigned repeat, cursor_timer;
    SDL_Keycode repeat_key;
    float wheel;
} C;

/* ---- keyboard --------------------------------------------------------- */

static Button button_of(SDL_Keycode k)
{
    switch (k) {
    case SDLK_UP: return B_UP;
    case SDLK_DOWN: return B_DOWN;
    case SDLK_LEFT: return B_LEFT;
    case SDLK_RIGHT: return B_RIGHT;
    case SDLK_RETURN: case SDLK_KP_ENTER: return B_CROSS;
    case SDLK_SPACE: return B_SPACE;
    case SDLK_ESCAPE: case SDLK_BACKSPACE: return B_CIRCLE;
    case SDLK_TAB: case SDLK_APPLICATION: return B_TRIANGLE;
    case SDLK_PAGEUP: return B_PAGE_UP;
    case SDLK_PAGEDOWN: return B_PAGE_DOWN;
    default: return B_NONE;
    }
}

/* False: no use for it. Letters come as text, not from here. */
static bool key_send(SDL_Keycode k, bool repeat)
{
    if (!scene_typing()) {
        Button b = button_of(k);
        if (b != B_NONE)
            scene_button(b, repeat);
        return b != B_NONE;
    }
    static const struct { SDL_Keycode key; EditKey edit; } edits[] = {
        {SDLK_RETURN, EDIT_OK}, {SDLK_KP_ENTER, EDIT_OK}, {SDLK_ESCAPE, EDIT_CANCEL},
        {SDLK_BACKSPACE, EDIT_BACKSPACE}, {SDLK_DELETE, EDIT_DELETE}, {SDLK_LEFT, EDIT_LEFT},
        {SDLK_RIGHT, EDIT_RIGHT}, {SDLK_HOME, EDIT_HOME}, {SDLK_END, EDIT_END}};
    for (unsigned i = 0; i < G_N_ELEMENTS(edits); i++)
        if (edits[i].key == k) {
            scene_type(edits[i].edit, NULL, repeat);
            return true;
        }
    return false;
}

static void repeat_stop(void)
{
    if (C.repeat)
        g_source_remove(C.repeat);
    C.repeat = 0;
}

/* The pace is the XMB's, not the system's. */
static gboolean repeat_fire(void *unused)
{
    (void)unused;
    C.repeat = g_timeout_add(ui_repeat_ms(), repeat_fire, NULL);
    key_send(C.repeat_key, true);
    return G_SOURCE_REMOVE;
}

static void key_down(const SDL_KeyboardEvent *e)
{
    if (e->repeat)
        return;
    repeat_stop();
    if (e->mod & SDL_KMOD_GUI) {
        if (e->key == SDLK_F)
            SDL_SetWindowFullscreen(C.window, !(SDL_GetWindowFlags(C.window) & SDL_WINDOW_FULLSCREEN));
        return;
    }
    app.hints = HINT_KEYS;
    if (!key_send(e->key, false))
        return;
    C.repeat_key = e->key;
    C.repeat = g_timeout_add((unsigned)M.KEY_DELAY_MS, repeat_fire, NULL);
}

/* ---- pointer ---------------------------------------------------------- */

static gboolean cursor_hide(void *unused)
{
    (void)unused;
    C.cursor_timer = 0;
    SDL_HideCursor();
    return G_SOURCE_REMOVE;
}

static void cursor_show(void)
{
    if (C.cursor_timer)
        g_source_remove(C.cursor_timer);
    C.cursor_timer = g_timeout_add(3000, cursor_hide, NULL);
    SDL_ShowCursor();
}

static void click(const SDL_MouseButtonEvent *e)
{
    if (boot_locked())
        return;
    cursor_show();
    float k = SDL_GetWindowPixelDensity(C.window);
    int n = e->button == SDL_BUTTON_LEFT ? 0 : e->button == SDL_BUTTON_RIGHT ? 1 : e->button == SDL_BUTTON_X1 ? 2 : -1;
    if (n >= 0)
        ui_click(e->x * k, e->y * k, n);
}

static void wheel(const SDL_MouseWheelEvent *e)
{
    C.wheel -= e->y; /* SDL: up is positive */
    int steps = (int)C.wheel;
    C.wheel -= steps;
    if (steps && !boot_locked())
        ui_wheel(steps);
}

/* ---- events ----------------------------------------------------------- */

static void event(const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_QUIT:
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED: C.stop = true; break;
    case SDL_EVENT_KEY_DOWN: key_down(&e->key); break;
    case SDL_EVENT_KEY_UP:
        if (e->key.key == C.repeat_key)
            repeat_stop();
        break;
    case SDL_EVENT_TEXT_INPUT:
        if (scene_typing())
            scene_type(EDIT_TEXT, e->text.text, false);
        break;
    case SDL_EVENT_MOUSE_MOTION: cursor_show(); break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN: click(&e->button); break;
    case SDL_EVENT_MOUSE_WHEEL: wheel(&e->wheel); break;
    case SDL_EVENT_WINDOW_FOCUS_GAINED:
        gamepad_set_active(true, false);
        C.hidden = false; /* nobody else says so after another program covered it */
        running_mac_menu_front();
        if (C.away) { /* what was done elsewhere */
            apps_scan();
            games_refresh();
            media_refresh();
            sound_refresh();
            if (app.running) {
                ui_launch_done();
                ui_select_category("cat:game", "running");
            }
        }
        C.away = false;
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST: /* another program is used now */
        repeat_stop();
        C.away = true;
        gamepad_set_active(false, false);
        break;
    case SDL_EVENT_WINDOW_OCCLUDED: /* may come late, when the menu is in front again */
        C.hidden = !(SDL_GetWindowFlags(C.window) & SDL_WINDOW_INPUT_FOCUS);
        break;
    case SDL_EVENT_WINDOW_MINIMIZED:
    case SDL_EVENT_WINDOW_HIDDEN: C.hidden = true; break;
    case SDL_EVENT_WINDOW_EXPOSED:
    case SDL_EVENT_WINDOW_RESTORED:
    case SDL_EVENT_WINDOW_SHOWN: C.hidden = false; break;
    default: gamepad_event(e); break;
    }
}

/* As on the console: from the game to the menu, and back. */
static void on_guide(void)
{
    if (SDL_GetWindowFlags(C.window) & SDL_WINDOW_INPUT_FOCUS) {
        if (app.running && !boot_locked())
            app.return_to_app();
        return;
    }
    if (SDL_GetWindowFlags(C.window) & SDL_WINDOW_MINIMIZED)
        SDL_RestoreWindow(C.window);
    running_mac_raise_menu();
}

static gboolean on_signal(void *unused)
{
    (void)unused;
    C.stop = true;
    return G_SOURCE_CONTINUE;
}

static bool quit_session(void)
{
    app.quit = true;
    return true;
}

/* ---- start ------------------------------------------------------------ */

static bool window_start(bool windowed)
{
    SDL_SetHint(SDL_HINT_MAC_SCROLL_MOMENTUM, "0");
    SDL_SetHint(SDL_HINT_JOYSTICK_ALLOW_BACKGROUND_EVENTS, "1"); /* for the PS button */
    SDL_SetAppMetadata("XMB", XMB_VERSION, "ztxmb");
    if (!SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMEPAD))
        return false;
    SDL_EnableScreenSaver(); /* a menu must not keep the display on */
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_PROFILE_MASK, SDL_GL_CONTEXT_PROFILE_CORE);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MAJOR_VERSION, 4);
    SDL_GL_SetAttribute(SDL_GL_CONTEXT_MINOR_VERSION, 1);
    SDL_GL_SetAttribute(SDL_GL_DEPTH_SIZE, 0);
    C.window = SDL_CreateWindow("XMB", 1280, 720, SDL_WINDOW_OPENGL | SDL_WINDOW_RESIZABLE |
                                SDL_WINDOW_HIGH_PIXEL_DENSITY | (windowed ? 0 : SDL_WINDOW_FULLSCREEN));
    if (!C.window || !(C.ctx = SDL_GL_CreateContext(C.window)))
        return false;
    SDL_SetWindowMinimumSize(C.window, 480, 270);
    SDL_GL_SetSwapInterval(1);
    SDL_RaiseWindow(C.window); /* started from a terminal it would stay without the keyboard */
    return true;
}

static void frame(void)
{
    int w = 0, h = 0;
    scene_step(g_get_monotonic_time() / 1e6);
    SDL_GetWindowSizeInPixels(C.window, &w, &h);
    if (w > 0 && h > 0 && scene_visible())
        scene_draw(w, h, true);
    SDL_GL_SwapWindow(C.window);
}

int sdl_run(bool boot, bool windowed)
{
    if (!window_start(windowed)) {
        g_printerr("no window: %s\n", SDL_GetError());
        return 1;
    }
    app.now = g_get_monotonic_time() / 1e6;
    app.quit_session = quit_session;
    gamepad_init();
    gamepad_on_guide = on_guide;
    running_mac_init();
    if (!scene_init(boot))
        return 1;
    gamepad_set_active(true, false);
    g_unix_signal_add(SIGTERM, on_signal, NULL);
    g_unix_signal_add(SIGINT, on_signal, NULL);
    cursor_hide(NULL);
    bool typing = false;
    while (!C.stop && !app.quit) {
        SDL_Event e;
        /* Nobody sees it: only timers and programs that were started go on. */
        if (C.hidden && SDL_WaitEventTimeout(&e, 50))
            event(&e);
        while (SDL_PollEvent(&e))
            event(&e);
        while (g_main_context_iteration(NULL, FALSE))
            ;
        if (scene_typing() != typing) {
            typing = !typing;
            if (typing)
                SDL_StartTextInput(C.window);
            else
                SDL_StopTextInput(C.window);
        }
        if (!C.hidden)
            frame();
    }
    gamepad_shutdown();
    if (wave_busy()) /* its thread cannot be stopped, nor may OpenGL go under it */
        _exit(0);
    SDL_GL_DestroyContext(C.ctx);
    SDL_DestroyWindow(C.window);
    return 0;
}
