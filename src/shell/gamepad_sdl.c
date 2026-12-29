/* Game controllers through SDL, for systems without evdev. */
#include "gamepad.h"
#include "app.h"
#include "gamepad_sdl.h"
#include "metrics.h"
#include "scene.h"
#include "ui.h"

static GPtrArray *pads;   /* SDL_Gamepad* */
static bool active;
void (*gamepad_on_guide)(void);
static int stick[2];      /* of the pad moved last: -1, 0, 1 */
static SDL_JoystickID stick_of;
static unsigned repeat_timer;
static Button held;

static gboolean repeat(void *unused)
{
    (void)unused;
    repeat_timer = 0;
    if (!active || held == B_NONE)
        return G_SOURCE_REMOVE;
    repeat_timer = g_timeout_add(ui_repeat_ms(), repeat, NULL);
    scene_button(held, true);
    return G_SOURCE_REMOVE;
}

static Button direction(void)
{
    int x = stick[0], y = stick[1];
    for (unsigned i = 0; i < pads->len; i++) {
        SDL_Gamepad *p = pads->pdata[i];
        int dx = SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_RIGHT) - SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_LEFT);
        int dy = SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_DOWN) - SDL_GetGamepadButton(p, SDL_GAMEPAD_BUTTON_DPAD_UP);
        if (dx || dy) {
            x = dx, y = dy;
            break;
        }
    }
    return y < 0 ? B_UP : y > 0 ? B_DOWN : x < 0 ? B_LEFT : x > 0 ? B_RIGHT : B_NONE;
}

static void update_direction(void)
{
    Button d = active ? direction() : B_NONE;
    if (d == held)
        return;
    held = d;
    if (repeat_timer)
        g_source_remove(repeat_timer);
    repeat_timer = 0;
    if (d != B_NONE) {
        scene_button(d, false);
        repeat_timer = g_timeout_add((unsigned)M.KEY_DELAY_MS, repeat, NULL);
    }
}

static Button button_of(SDL_Gamepad *p, SDL_GamepadButton b)
{
    switch (b) { /* the letters printed on it count, not the places */
    case SDL_GAMEPAD_BUTTON_START: return B_START;
    case SDL_GAMEPAD_BUTTON_LEFT_SHOULDER: return B_PAGE_UP;
    case SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER: return B_PAGE_DOWN;
    default: break;
    }
    switch (SDL_GetGamepadButtonLabel(p, b)) {
    case SDL_GAMEPAD_BUTTON_LABEL_A: case SDL_GAMEPAD_BUTTON_LABEL_CROSS: return B_CROSS;
    case SDL_GAMEPAD_BUTTON_LABEL_B: case SDL_GAMEPAD_BUTTON_LABEL_CIRCLE: return B_CIRCLE;
    case SDL_GAMEPAD_BUTTON_LABEL_X: case SDL_GAMEPAD_BUTTON_LABEL_SQUARE: return B_SQUARE;
    case SDL_GAMEPAD_BUTTON_LABEL_Y: case SDL_GAMEPAD_BUTTON_LABEL_TRIANGLE: return B_TRIANGLE;
    default: return B_NONE;
    }
}

static HintStyle hints_of(SDL_Gamepad *p)
{
    SDL_GamepadType t = SDL_GetGamepadType(p);
    return t == SDL_GAMEPAD_TYPE_PS3 || t == SDL_GAMEPAD_TYPE_PS4 || t == SDL_GAMEPAD_TYPE_PS5 ? HINT_SONY : HINT_LETTERS;
}

void gamepad_event(const SDL_Event *e)
{
    if (!pads)
        return;
    switch (e->type) {
    case SDL_EVENT_GAMEPAD_ADDED: {
        SDL_Gamepad *p = SDL_OpenGamepad(e->gdevice.which);
        if (p && g_ptr_array_find(pads, p, NULL))
            SDL_CloseGamepad(p); /* it only counts how often it was opened */
        else if (p)
            g_ptr_array_add(pads, p);
        break;
    }
    case SDL_EVENT_GAMEPAD_REMOVED: {
        SDL_Gamepad *p = SDL_GetGamepadFromID(e->gdevice.which);
        if (p && g_ptr_array_remove(pads, p))
            SDL_CloseGamepad(p);
        if (stick_of == e->gdevice.which)
            stick[0] = stick[1] = 0;
        update_direction();
        break;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        int a = e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTX ? 0 : e->gaxis.axis == SDL_GAMEPAD_AXIS_LEFTY ? 1 : -1;
        if (a < 0)
            break;
        float v = e->gaxis.value / 32767.0f;
        /* Two thresholds, so that a stick near the edge does not flutter. */
        if (v > 0.55f || v < -0.55f)
            stick[a] = v > 0 ? 1 : -1, stick_of = e->gaxis.which;
        else if (v < 0.35f && v > -0.35f && stick_of == e->gaxis.which)
            stick[a] = 0;
        update_direction();
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN: {
        SDL_Gamepad *p = SDL_GetGamepadFromID(e->gbutton.which);
        if (e->gbutton.button == SDL_GAMEPAD_BUTTON_GUIDE) {
            if (gamepad_on_guide)
                gamepad_on_guide();
        } else if (active && p) {
            app.hints = hints_of(p);
            Button b = button_of(p, e->gbutton.button);
            if (b != B_NONE)
                scene_button(b, false);
        }
        update_direction();
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_UP:
        update_direction();
        break;
    default:
        break;
    }
}

/* SDL reports the ones already there as added. */
void gamepad_init(void) { pads = g_ptr_array_new(); }

void gamepad_set_active(bool on, bool grab)
{
    (void)grab; /* other programs cannot be kept from a controller here */
    bool woke = on && !active;
    active = on;
    if (!pads)
        return;
    if (woke) /* a stick still held from the game must be let go first */
        held = direction();
    if (!on) {
        held = B_NONE;
        if (repeat_timer)
            g_source_remove(repeat_timer);
        repeat_timer = 0;
    }
}

void gamepad_shutdown(void)
{
    if (!pads)
        return;
    gamepad_set_active(false, false);
    for (unsigned i = 0; i < pads->len; i++)
        SDL_CloseGamepad(pads->pdata[i]);
    g_ptr_array_free(pads, TRUE);
    pads = NULL;
}
