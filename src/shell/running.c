#include "running.h"
#include "util.h"
#include "wl.h"
#include <string.h>

static void do_quit(const char *arg, int n)
{
    (void)arg, (void)n;
    if (app.close_active)
        app.close_active();
}

static void ask_quit(Item *it)
{
    (void)it;
    dialog_confirm(app.app_title, tr("impose_plugin/msg_game_quit_ask", "Do you want to quit the game?"),
                   NULL, do_quit, NULL, 0);
}

static void act_return(Item *it)
{
    (void)it;
    app_set_mode(MODE_HIDDEN);
}

static void opt_close(const char *arg, int n)
{
    (void)arg, (void)n;
    do_quit(NULL, 0);
}

static void opt_move(const char *arg, int n)
{
    if (n < 0) { /* Move to primary */
        const char *primary = tile_primary();
        if (primary && *primary)
            tile_move_active(primary);
        return;
    }
    GPtrArray *secs = tile_secondaries();
    if (secs && (unsigned)n < secs->len)
        tile_move_active(secs->pdata[n]);
}

static void opt_resize(const char *arg, int n)
{
    (void)arg;
    tile_resize_active(n);
}

static void running_options(Item *it)
{
    (void)it;
    panel_add("Close", false, opt_close, NULL, 0);
    const char *primary = tile_primary();
    if (primary && *primary)
        panel_add("Move to primary", false, opt_move, NULL, -1);
    GPtrArray *secs = tile_secondaries();
    if (secs)
        for (unsigned i = 0; i < secs->len; i++) {
            char *label = g_strdup_printf("Move to %s", (const char *)secs->pdata[i]);
            panel_add(label, false, opt_move, NULL, (int)i);
            g_free(label);
        }
    /* Only meaningful while one app is tiled alone on its display;
     * with several apps the tiling layout wins over these. */
    panel_add("Size: full width", false, opt_resize, NULL, 0);
    panel_add("Size: half width", false, opt_resize, NULL, 1);
    panel_add("Size: two-thirds width", false, opt_resize, NULL, 2);
    panel_add("Size: one-third width", false, opt_resize, NULL, 3);
}

void running_add_items(Level *l)
{
    if (!app.running)
        return;
    const char *name = app.app_title && *app.app_title ? app.app_title
                       : app.app_id && *app.app_id ? app.app_id : "Application";
    Item *it = ui_item(l, "running", name, "Return to the running software");
    it->activate = act_return;
    it->options = running_options;
    if (app.app_id && *app.app_id)
        item_icon(it, IMG_THEME, app.app_id, "app");
    else
        item_icon(it, IMG_BUILTIN, "app", NULL);
    it = ui_item(l, "quit", tr("explore_category_game/msg_game_quit2", "Quit Game"), NULL);
    it->activate = ask_quit;
    item_icon(it, IMG_BUILTIN, "close", NULL);
}

bool running_is_game(const char *title)
{
    return app.running && app.app_title && strcasestr(app.app_title, title);
}
