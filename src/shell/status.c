#include "status.h"
#include "util.h"
#include <stdlib.h>
#include <string.h>

Status status = {.battery = -1};

#ifndef __APPLE__ /* there: status_mac.c */
static char *sys(const char *base, const char *name, const char *file)
{
    char *p = g_build_filename(base, name, file, NULL), *v = read_file_line(p);
    g_free(p);
    return v;
}

static void poll_battery(void)
{
    static const char base[] = "/sys/class/power_supply";
    status.battery = -1;
    status.charging = false;
    GDir *d = g_dir_open(base, 0, NULL);
    const char *n;
    while (d && (n = g_dir_read_name(d))) {
        char *type = sys(base, n, "type"), *scope = sys(base, n, "scope");
        /* scope=Device is the battery of a mouse or gamepad. */
        if (!g_strcmp0(type, "Battery") && g_strcmp0(scope, "Device")) {
            char *cap = sys(base, n, "capacity"), *st = sys(base, n, "status");
            if (cap)
                status.battery = CLAMP(atoi(cap), 0, 100);
            status.charging = !g_strcmp0(st, "Charging");
            g_free(cap);
            g_free(st);
        }
        g_free(type);
        g_free(scope);
    }
    if (d)
        g_dir_close(d);
}

static void poll_net(void)
{
    static const char base[] = "/sys/class/net";
    NetState best = NET_NONE;
    GDir *d = g_dir_open(base, 0, NULL);
    const char *n;
    while (d && (n = g_dir_read_name(d))) {
        char *dev = g_build_filename(base, n, "device", NULL); /* real hardware only */
        char *wl = g_build_filename(base, n, "wireless", NULL);
        char *st = sys(base, n, "operstate");
        if (!g_strcmp0(st, "up") && g_file_test(dev, G_FILE_TEST_EXISTS)) {
            if (!g_file_test(wl, G_FILE_TEST_EXISTS))
                best = NET_WIRED;
            else if (best == NET_NONE)
                best = NET_WIFI;
        }
        g_free(dev);
        g_free(wl);
        g_free(st);
    }
    if (d)
        g_dir_close(d);
    status.net = best;
}

void status_poll(void)
{
    poll_battery();
    poll_net();
}
#endif

const char *status_date_order(void)
{
    static const char *const o[] = {"mdy", "dmy", "ymd"};
    return o[CLAMP(config_int("date_format", 0), 0, 2)];
}

bool status_24h(void) { return config_int("clock_24h", 1) != 0; }

char *status_format_date(GDateTime *t)
{
    const char *o = status_date_order();
    return g_date_time_format(t, o[0] == 'm' ? "%-m/%-d/%Y" : o[0] == 'd' ? "%-d/%-m/%Y" : "%Y/%-m/%-d");
}

char *status_format_clock(GDateTime *t)
{
    return g_date_time_format(t, status_24h() ? "%-H:%M" : "%-I:%M %p");
}
