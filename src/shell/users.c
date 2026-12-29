#include "users.h"
#include "running.h"
#include "util.h"
#include <pwd.h>
#include <string.h>
#include <unistd.h>

enum { S_OFF, S_RESTART, S_SUSPEND, S_LOGOUT };

static void failed(bool ok, const char *out, void *u)
{
    (void)u;
    if (!ok)
        dialog_message(NULL, proc_error(out, "The operation could not be performed."));
}

static void session_do(const char *arg, int what)
{
    (void)arg;
    if (what == S_LOGOUT) {
        if (app.dry_run) {
            g_printerr("dry-run: log out\n");
            return;
        }
        if (app.quit_session && app.quit_session())
            return;
        const char *id = g_getenv("XDG_SESSION_ID");
        if (id)
            proc_change(ARGV("loginctl", "terminate-session", id), 10000, failed, NULL);
        else
            app.quit = true;
        return;
    }
#ifdef __APPLE__
    proc_change(ARGV("pmset", "sleepnow"), 20000, failed, NULL);
#else
    static const char *const verb[] = {"poweroff", "reboot", "suspend"};
    proc_change(ARGV("systemctl", verb[what]), 20000, failed, NULL);
#endif
}

static void ask(Item *it)
{
    static const char *const q[] = {
        "Do you want to turn off the system?", "Do you want to restart the system?",
        "Do you want to put the system in standby mode?", "Do you want to log out?"};
#ifdef __APPLE__
    if (it->num == S_LOGOUT) {
        dialog_confirm(NULL, "Do you want to quit XMB?", NULL, session_do, NULL, S_LOGOUT);
        return;
    }
#endif
    const char *text = it->num == S_OFF ? tr("explore_category_user/msg_turnoff_system_ask", q[0])
                     : it->num == S_LOGOUT ? tr("explore_category_user/msg_logout_ask", q[3])
                                           : q[it->num];
    dialog_confirm(NULL, text, NULL, session_do, NULL, it->num);
}

static void add(Level *l, const char *key, const char *title, const char *icon, int what)
{
    Item *it = ui_item(l, key, title, NULL);
    it->num = what;
    it->activate = ask;
    item_icon(it, IMG_BUILTIN, icon, NULL);
}

static void user_info(const char *arg, int n)
{
    (void)arg, (void)n;
    struct passwd *pw = getpwuid(getuid());
    if (!pw)
        return;
    dialog_info(tr("explore_category_user/msg_info", "Information"), NULL);
    dialog_line(tr("explore_category_user/msg_user_name", "User Name"), pw->pw_name);
    dialog_line("Home Folder", pw->pw_dir);
    dialog_line("Session", g_getenv("XDG_SESSION_ID"));
}

#ifndef __APPLE__
static void user_logout(const char *arg, int n)
{
    (void)arg, (void)n;
    dialog_confirm(NULL, tr("explore_category_user/msg_logout_ask", "Do you want to log out?"),
                   NULL, session_do, NULL, S_LOGOUT);
}
#endif

static void user_options(Item *it)
{
    (void)it;
#ifndef __APPLE__
    panel_add(tr("explore_category_user/msg_logout", "Log Out"), false, user_logout, NULL, 0);
#endif
    panel_add(tr("explore_category_user/msg_info", "Information"), false, user_info, NULL, 0);
}

static void act_user(Item *it)
{
    (void)it;
    user_info(NULL, 0);
}

void users_populate(Level *l)
{
#ifdef __APPLE__ /* the system has its own menu for the rest */
    add(l, "suspend", "Standby Mode", "suspend", S_SUSPEND);
    add(l, "logout", "Quit XMB", "logout", S_LOGOUT);
#else
    add(l, "off", tr("explore_category_user/msg_power_off_console2", "Turn Off System"), "power", S_OFF);
    add(l, "restart", "Restart System", "restart", S_RESTART);
    add(l, "suspend", "Standby Mode", "suspend", S_SUSPEND);
    add(l, "logout", tr("explore_category_user/msg_logout", "Log Out"), "logout", S_LOGOUT);
#endif
    struct passwd *pw = getpwuid(getuid());
    if (!pw)
        return;
    char *full = g_strdup(pw->pw_gecos ? pw->pw_gecos : "");
    full[strcspn(full, ",")] = 0;
    Item *it = ui_item(l, "user", *full ? full : pw->pw_name, NULL);
    g_free(full);
    it->activate = act_user;
    it->options = user_options;
    item_icon(it, IMG_BUILTIN, "user", NULL);
}
