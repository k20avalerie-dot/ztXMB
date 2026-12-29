#include "settings.h"
#include "apps.h"
#include "games.h"
#include "padmap.h"
#include "util.h"
#include <string.h>

Item *set_row(Level *l, const char *key, const char *title, const char *info, const char *value,
              void (*activate)(Item *))
{
    Item *it = ui_item(l, key, title, info);
    it->value = g_strdup(value);
    it->activate = activate;
    item_icon(it, IMG_BUILTIN, "setting", NULL);
    return it;
}

/* ---- Accessory Settings ---- */

static void act_padmap(Item *it)
{
    (void)it;
    padmap_open();
}

static void accessory_populate(Level *l)
{
    if (bluetooth_available()) {
        Item *it = set_row(l, "bt", SYS("msg_bt_device_utility", "Manage Bluetooth\xC2\xAE Devices"),
            SYS("msg_bt_device_utility_explanation", "Register or manage Bluetooth\xC2\xAE devices "
                "such as headsets, keyboards and mouse devices."), NULL, bluetooth_open);
        it->submenu = true;
    }
    if (padmap_available()) {
        Item *it = set_row(l, "padmap", "Keyboard Controller Settings",
            "Sets which keys of the keyboard act as the buttons of a controller.", NULL, act_padmap);
        it->submenu = true;
    }
}

/* ---- the column ---- */

static const struct {
    const char *key, *id, *title, *info, *icon;
    Populate populate;
    bool (*shown)(void);
    void (*refresh)(void);
} rows[] = {
    {"game", "msg_game_setting", "Game Settings", "Adjusts settings for games.", "set-game",
     games_systems_populate, games_have_systems, games_refresh},
    {"system", "msg_console_setting", "System Settings", "Adjusts settings for this system.",
     "set-system", system_populate, NULL, NULL},
    {"theme", "msg_theme_settings", "Theme Settings", "Adjusts settings for the theme.", "theme",
     theme_populate, NULL, NULL},
    {"date", "msg_datetime_setting", "Date and Time Settings", "Adjusts settings for the date and time.",
     "clock", datetime_populate, NULL, NULL},
    {"power", "msg_power_saving_setting", "Power Save Settings", "Adjusts settings for power saving.",
     "power-save", power_populate, power_available, power_refresh},
    {"accessory", "msg_pd_setting", "Accessory Settings", "Adjusts settings for connected devices.",
     "accessory", accessory_populate, NULL, NULL},
    {"display", "msg_display_setting", "Display Settings", "Adjusts settings for the display.",
     "display", display_populate, NULL, NULL},
    {"sound", "msg_sound_setting", "Sound Settings", "Adjusts settings for sound output.", "sound",
     sound_populate, NULL, sound_refresh},
#ifndef __APPLE__ /* only NetworkManager is known */
    {"network", "msg_net_setting", "Network Settings", "Adjusts settings for the network.",
     "set-network", network_populate, NULL, network_refresh},
#endif
};

static bool accessory_shown(void) { return bluetooth_available() || padmap_available(); }

static void act_open(Item *it)
{
    char *key = g_strconcat("set:", rows[it->num].key, NULL);
    ui_push(key, it->title, rows[it->num].populate, NULL);
    g_free(key);
    if (rows[it->num].refresh)
        rows[it->num].refresh();
}

void settings_populate(Level *l)
{
    for (unsigned i = 0; i < G_N_ELEMENTS(rows); i++) {
        if (rows[i].shown && !rows[i].shown())
            continue;
        if (rows[i].populate == accessory_populate && !accessory_shown())
            continue;
        char *t = g_strconcat("explore_category_sysconf/", rows[i].id, NULL);
        char *e = g_strconcat(t, "_explanation", NULL);
        Item *it = ui_item(l, rows[i].key, tr(t, rows[i].title), tr(e, rows[i].info));
        g_free(t);
        g_free(e);
        it->num = i;
        it->submenu = true;
        it->activate = act_open;
        item_icon(it, IMG_BUILTIN, rows[i].icon, NULL);
    }
    apps_add_folder(l, COL_SETTINGS);
}
