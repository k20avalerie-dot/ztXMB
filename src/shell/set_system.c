/* System Settings: System Information, all read from the running system. */
#include "settings.h"
#include "util.h"
#include "media.h"
#include "setup.h"
#ifdef __APPLE__
#include "status_mac.h"
#endif
#include <GLES2/gl2.h>
#include <string.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>

#ifndef __APPLE__
static char *field(const char *file, const char *key, const char *sep)
{
    char *text = NULL, *val = NULL;
    if (!g_file_get_contents(file, &text, NULL, NULL))
        return NULL;
    char **lines = g_strsplit(text, "\n", -1);
    for (char **l = lines; *l && !val; l++)
        if (g_str_has_prefix(*l, key)) {
            char *s = strstr(*l, sep);
            if (s)
                val = g_strstrip(g_strdup(s + strlen(sep)));
        }
    g_strfreev(lines);
    g_free(text);
    if (val && val[0] == '"') {
        char *u = g_shell_unquote(val, NULL);
        if (u) {
            g_free(val);
            val = u;
        }
    }
    return val;
}
#endif

static void line_free(const char *k, char *v)
{
    dialog_line(k, v);
    g_free(v);
}

static void act_info(Item *it)
{
    struct utsname un;
    struct statvfs vfs;
    dialog_info(it->title, NULL);
#ifdef __APPLE__
    line_free("System Software", mac_version());
#else
    line_free("System Software", field("/etc/os-release", "PRETTY_NAME=", "="));
#endif
    if (uname(&un) == 0)
        dialog_line("Kernel", un.release);
#ifdef __APPLE__
    line_free("Model", mac_model());
    line_free("Processor", mac_processor());
#else
    char *vendor = read_file_line("/sys/class/dmi/id/sys_vendor");
    char *model = read_file_line("/sys/class/dmi/id/product_name");
    if (model)
        line_free("Model", vendor && !g_str_has_prefix(model, vendor)
                               ? g_strdup_printf("%s %s", vendor, model) : g_strdup(model));
    g_free(vendor);
    g_free(model);
    line_free("Processor", field("/proc/cpuinfo", "model name", ": "));
#endif
    dialog_line("Graphics", (const char *)glGetString(GL_RENDERER));
#ifdef __APPLE__
    guint64 unused, all;
    if (mac_memory(&unused, &all)) {
        char *a = g_format_size_full(unused, G_FORMAT_SIZE_IEC_UNITS), *t = g_format_size_full(all, G_FORMAT_SIZE_IEC_UNITS);
        line_free("Memory (Free / Total)", g_strdup_printf("%s / %s", a, t));
        g_free(a);
        g_free(t);
    }
#else
    char *mem = field("/proc/meminfo", "MemTotal:", ":"), *avail = field("/proc/meminfo", "MemAvailable:", ":");
    if (mem && avail) {
        char *a = g_format_size_full(g_ascii_strtoull(avail, NULL, 10) * 1024, G_FORMAT_SIZE_IEC_UNITS);
        char *t = g_format_size_full(g_ascii_strtoull(mem, NULL, 10) * 1024, G_FORMAT_SIZE_IEC_UNITS);
        line_free("Memory (Free / Total)", g_strdup_printf("%s / %s", a, t));
        g_free(a);
        g_free(t);
    }
    g_free(mem);
    g_free(avail);
#endif
    if (statvfs(g_get_home_dir(), &vfs) == 0) {
        char *f = format_size((guint64)vfs.f_bavail * vfs.f_frsize);
        char *t = format_size((guint64)vfs.f_blocks * vfs.f_frsize);
        line_free("System Storage (Free / Total)", g_strdup_printf("%s / %s", f, t));
        g_free(f);
        g_free(t);
    }
    dialog_line("Host Name", g_get_host_name());
#ifdef __APPLE__
    long m = mac_uptime() / 60;
    if (m >= 0)
        line_free("Running Time", g_strdup_printf("%ld h %02ld min", m / 60, m % 60));
#else
    char *up = read_file_line("/proc/uptime");
    if (up) {
        long m = (long)(g_ascii_strtod(up, NULL) / 60);
        line_free("Running Time", g_strdup_printf("%ld h %02ld min", m / 60, m % 60));
    }
    g_free(up);
#endif
    dialog_line("Menu Version", XMB_VERSION);
}

static void act_setup(Item *it)
{
    (void)it;
    setup_start();
}

void system_populate(Level *l)
{
    if (setup_possible())
        set_row(l, "setup", "Install System Software", "Installs this system on a drive of this computer.", NULL, act_setup);
    set_row(l, "info", SYS("msg_console_info", "System Information"),
            /* The original's text names addresses that are under Network here. */
            "Displays information such as the system software version, the hardware and the free space on the "
            "system storage.", NULL, act_info);
}
