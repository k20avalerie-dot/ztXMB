#include "nowplaying.h"
#include "audio.h"
#include "metrics.h"
#include "notify.h"
#include "settings.h"
#include "util.h"
#include "vis_canyon.h"
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <string.h>

static struct {
    GDBusConnection *bus;
    char *bus_name;
    char *status;   /* "Playing", "Paused", "Stopped" */
    char *title;
    char *artist;
    char *album;
    char *art_url;
    char *art_path; /* local cached file path */
    gint64 length_us;
    gint64 pos_us;
    double pos_at;  /* app.now when pos_us was read */
    bool active;
    bool initialized;
} NP;

static void push_card(void);

static void clear_track(void)
{
    g_clear_pointer(&NP.bus_name, g_free);
    g_clear_pointer(&NP.status, g_free);
    g_clear_pointer(&NP.title, g_free);
    g_clear_pointer(&NP.artist, g_free);
    g_clear_pointer(&NP.album, g_free);
    g_clear_pointer(&NP.art_url, g_free);
    g_clear_pointer(&NP.art_path, g_free);
    NP.length_us = 0;
    NP.pos_us = 0;
    NP.pos_at = 0;
    NP.active = false;
}

/* ---- asynchronous album art download ---- */

typedef struct { char *url; char *dest; } ArtJob;

static gboolean art_ready_cb(void *data)
{
    ArtJob *j = data;
    if (NP.art_url && !g_strcmp0(NP.art_url, j->url)) {
        g_free(NP.art_path);
        NP.art_path = g_strdup(j->dest);
        push_card();
        ui_rebuild("cat:music");
        if (app.wake)
            app.wake();
    }
    g_free(j->url);
    g_free(j->dest);
    g_free(j);
    return G_SOURCE_REMOVE;
}

static void *art_worker(void *data)
{
    ArtJob *j = data;
    if (!g_file_test(j->dest, G_FILE_TEST_EXISTS)) {
        char *tmp = g_strconcat(j->dest, ".tmp", NULL);
        char *argv[] = {"curl", "-fsSL", "--max-time", "8", "-o", tmp, j->url, NULL};
        int status = 0;
        if (g_spawn_sync(NULL, argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                         NULL, NULL, NULL, NULL, &status, NULL) &&
            status == 0 && g_file_test(tmp, G_FILE_TEST_EXISTS)) {
            g_rename(tmp, j->dest);
        } else {
            g_unlink(tmp);
        }
        g_free(tmp);
    }
    if (g_file_test(j->dest, G_FILE_TEST_EXISTS))
        g_idle_add(art_ready_cb, j);
    else {
        g_free(j->url);
        g_free(j->dest);
        g_free(j);
    }
    return NULL;
}

static void fetch_art(const char *url)
{
    g_clear_pointer(&NP.art_path, g_free);
    if (!url || !*url)
        return;
    if (g_str_has_prefix(url, "file://")) {
        NP.art_path = g_filename_from_uri(url, NULL, NULL);
        return;
    }
    if (!g_str_has_prefix(url, "http://") && !g_str_has_prefix(url, "https://"))
        return;
    char *dir = g_build_filename(g_get_user_cache_dir(), "zrn-xmb", "art", NULL);
    g_mkdir_with_parents(dir, 0700);
    char *hash = g_compute_checksum_for_string(G_CHECKSUM_SHA1, url, -1);
    char *dest = g_strdup_printf("%s/%s.jpg", dir, hash);
    g_free(hash);
    g_free(dir);
    if (g_file_test(dest, G_FILE_TEST_EXISTS)) {
        NP.art_path = dest;
        return;
    }
    ArtJob *j = g_new0(ArtJob, 1);
    j->url = g_strdup(url);
    j->dest = dest;
    GThread *t = g_thread_new("art-fetch", art_worker, j);
    g_thread_unref(t);
}

/* ---- MPRIS D-Bus polling ---- */

static char *dup_meta_str(GVariant *meta, const char *key)
{
    GVariant *v = g_variant_lookup_value(meta, key, NULL);
    if (!v)
        return NULL;
    char *out = NULL;
    if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING)) {
        out = g_strdup(g_variant_get_string(v, NULL));
    } else if (g_variant_is_of_type(v, G_VARIANT_TYPE_STRING_ARRAY)) {
        gsize n = 0;
        const char **arr = g_variant_get_strv(v, &n);
        if (n > 0)
            out = g_strjoinv(", ", (char **)arr);
        g_free(arr);
    }
    g_variant_unref(v);
    return out;
}

static gint64 dup_meta_i64(GVariant *meta, const char *key)
{
    GVariant *v = g_variant_lookup_value(meta, key, NULL);
    if (!v)
        return 0;
    gint64 out = 0;
    if (g_variant_is_of_type(v, G_VARIANT_TYPE_INT64))
        out = g_variant_get_int64(v);
    else if (g_variant_is_of_type(v, G_VARIANT_TYPE_UINT64))
        out = (gint64)g_variant_get_uint64(v);
    g_variant_unref(v);
    return out;
}

static void query_player(GDBusConnection *bus, const char *name, char **out_status, char **out_title,
                         char **out_artist, char **out_album, char **out_art,
                         gint64 *out_len, gint64 *out_pos)
{
    *out_status = *out_title = *out_artist = *out_album = *out_art = NULL;
    *out_len = *out_pos = 0;
    GVariant *res = g_dbus_connection_call_sync(
        bus, name, "/org/mpris/MediaPlayer2",
        "org.freedesktop.DBus.Properties", "GetAll",
        g_variant_new("(s)", "org.mpris.MediaPlayer2.Player"),
        G_VARIANT_TYPE("(a{sv})"), G_DBUS_CALL_FLAGS_NONE, 150, NULL, NULL);
    if (!res)
        return;
    GVariant *dict = g_variant_get_child_value(res, 0);
    GVariant *st = g_variant_lookup_value(dict, "PlaybackStatus", G_VARIANT_TYPE_STRING);
    if (st) {
        *out_status = g_strdup(g_variant_get_string(st, NULL));
        g_variant_unref(st);
    }
    GVariant *pos = g_variant_lookup_value(dict, "Position", G_VARIANT_TYPE_INT64);
    if (pos) {
        *out_pos = g_variant_get_int64(pos);
        g_variant_unref(pos);
    }
    GVariant *meta = g_variant_lookup_value(dict, "Metadata", G_VARIANT_TYPE("a{sv}"));
    if (meta) {
        *out_title = dup_meta_str(meta, "xesam:title");
        *out_artist = dup_meta_str(meta, "xesam:artist");
        *out_album = dup_meta_str(meta, "xesam:album");
        *out_art = dup_meta_str(meta, "mpris:artUrl");
        *out_len = dup_meta_i64(meta, "mpris:length");
        g_variant_unref(meta);
    }
    g_variant_unref(dict);
    g_variant_unref(res);
}

typedef struct {
    GDBusConnection *bus;
    bool ok;
    char *name, *status, *title, *artist, *album, *art;
    gint64 len, pos;
} Refresh;

/* On a worker: a player that hangs must not hold up the menu. */
static void refresh_work(void *p)
{
    Refresh *r = p;
    GVariant *names_res = g_dbus_connection_call_sync(
        r->bus, "org.freedesktop.DBus", "/org/freedesktop/DBus",
        "org.freedesktop.DBus", "ListNames", NULL,
        G_VARIANT_TYPE("(as)"), G_DBUS_CALL_FLAGS_NONE, 150, NULL, NULL);
    if (!names_res)
        return;

    char *best_name = NULL, *best_status = NULL, *best_title = NULL;
    char *best_artist = NULL, *best_album = NULL, *best_art = NULL;
    gint64 best_len = 0, best_pos = 0;
    int best_score = 0;

    GVariantIter *iter = NULL;
    g_variant_get(names_res, "(as)", &iter);
    const char *name = NULL;
    while (g_variant_iter_loop(iter, "&s", &name)) {
        if (!g_str_has_prefix(name, "org.mpris.MediaPlayer2."))
            continue;
        char *st = NULL, *ti = NULL, *ar = NULL, *al = NULL, *art = NULL;
        gint64 len = 0, pos = 0;
        query_player(r->bus, name, &st, &ti, &ar, &al, &art, &len, &pos);
        if (st && ti && *ti) {
            int score = 1;
            if (!g_strcmp0(st, "Playing"))
                score = 10;
            else if (!g_strcmp0(st, "Paused"))
                score = 5;
            if (strstr(name, "sone"))
                score += 20;
            if (score > best_score) {
                g_free(best_name);
                g_free(best_status);
                g_free(best_title);
                g_free(best_artist);
                g_free(best_album);
                g_free(best_art);
                best_score = score;
                best_name = g_strdup(name);
                best_status = st;
                best_title = ti;
                best_artist = ar;
                best_album = al;
                best_art = art;
                best_len = len;
                best_pos = pos;
                continue;
            }
        }
        g_free(st);
        g_free(ti);
        g_free(ar);
        g_free(al);
        g_free(art);
    }
    g_variant_iter_free(iter);
    g_variant_unref(names_res);
    *r = (Refresh){r->bus, true, best_name, best_status, best_title, best_artist, best_album, best_art,
                   best_len, best_pos};
}

static void refresh(void);
static bool refreshing, refresh_again;

static void refresh_done(void *p)
{
    Refresh *r = p;
    refreshing = false;
    if (!r->ok) {
        g_free(r);
        goto out;
    }
    char *best_name = r->name, *best_status = r->status, *best_title = r->title;
    char *best_artist = r->artist, *best_album = r->album, *best_art = r->art;
    gint64 best_len = r->len, best_pos = r->pos;
    g_free(r);

    bool track_changed = g_strcmp0(best_title, NP.title) != 0 ||
                         g_strcmp0(best_artist, NP.artist) != 0;
    bool art_changed = g_strcmp0(best_art, NP.art_url) != 0;
    bool changed = (best_name != NULL) != NP.active ||
                   g_strcmp0(best_name, NP.bus_name) != 0 ||
                   g_strcmp0(best_status, NP.status) != 0 ||
                   track_changed || art_changed ||
                   g_strcmp0(best_album, NP.album) != 0;

    if (best_name) {
        NP.pos_us = best_pos;
        NP.length_us = best_len;
        NP.pos_at = app.now;
    }

    if (changed) {
        char *old_art = g_strdup(NP.art_path);
        bool was_init = NP.initialized;
        clear_track();
        if (best_name) {
            NP.bus_name = best_name;
            NP.status = best_status;
            NP.title = best_title;
            NP.artist = best_artist;
            NP.album = best_album;
            NP.art_url = best_art;
            NP.length_us = best_len;
            NP.pos_us = best_pos;
            NP.pos_at = app.now;
            NP.active = true;
            if (art_changed)
                fetch_art(NP.art_url);
            else
                NP.art_path = g_strdup(old_art);
            best_name = best_status = best_title = best_artist = best_album = best_art = NULL;

            if (was_init && track_changed && app.mode != MODE_HIDDEN &&
                !g_strcmp0(NP.status, "Playing")) {
                char *msg = (NP.artist && *NP.artist)
                            ? g_strdup_printf("%s\n%s", NP.title, NP.artist)
                            : g_strdup(NP.title);
                notify_ex("music", msg, SND_OK);
                g_free(msg);
            }
        }
        g_free(old_art);
        push_card();
        ui_rebuild("cat:music");
    }
    g_free(best_name);
    g_free(best_status);
    g_free(best_title);
    g_free(best_artist);
    g_free(best_album);
    g_free(best_art);
    NP.initialized = true;
out:
    if (refresh_again) {
        refresh_again = false;
        refresh();
    }
}

static void refresh(void)
{
    if (!NP.bus)
        return;
    if (refreshing) { /* what is under way may have asked before the change */
        refresh_again = true;
        return;
    }
    refreshing = true;
    Refresh *r = g_new0(Refresh, 1);
    r->bus = NP.bus;
    job_run(refresh_work, refresh_done, r);
}

static void mpris_call(const char *method)
{
    if (!NP.bus || !NP.bus_name)
        return;
    g_dbus_connection_call(NP.bus, NP.bus_name, "/org/mpris/MediaPlayer2",
                           "org.mpris.MediaPlayer2.Player", method, NULL,
                           NULL, G_DBUS_CALL_FLAGS_NONE, 200, NULL, NULL, NULL);
}

static gboolean refresh_once_cb(void *unused)
{
    (void)unused;
    refresh();
    return G_SOURCE_REMOVE;
}

static void act_player_cmd(const char *cmd, int n)
{
    (void)n;
    mpris_call(cmd);
    g_timeout_add(150, refresh_once_cb, NULL);
}

static void set_bg(const char *mode, const char *toast)
{
    config_set_str("background", mode);
    theme_load();
    ui_rebuild("cat:music");
    ui_rebuild("set:theme");
    if (toast) {
        notify("music", toast);
        audio_play(SND_OK);
    }
}

static void toggle_canyon(const char *arg, int n)
{
    (void)arg, (void)n;
    if (theme.background == BG_CANYON)
        set_bg("wave", "Visualizer Off");
    else
        set_bg("canyon", "Canyon Visualizer");
}

static void toggle_earth(const char *arg, int n)
{
    (void)arg, (void)n;
    if (theme.background == BG_EARTH)
        set_bg("wave", "Visualizer Off");
    else
        set_bg("earth", "Earth Visualizer");
}

static void set_canyon_preset(const char *v, int n)
{
    (void)n;
    config_set_str("canyon_preset", v);
    config_set_str("background", "canyon");
    theme_load();
    ui_rebuild("cat:music");
    ui_rebuild("set:theme");
}

static void set_earth_view(const char *v, int n)
{
    (void)n;
    config_set_str("earth_view", v);
    config_set_str("background", "earth");
    theme_load();
    ui_rebuild("cat:music");
    ui_rebuild("set:theme");
}

static void set_auto(const char *kind, int on)
{
    config_set_int("visualizer_auto", on);
    if (kind && *kind)
        config_set_str("visualizer_auto_kind", kind);
    theme_load();
    ui_rebuild("cat:music");
    ui_rebuild("set:theme");
}

static void act_nowplaying(Item *it)
{
    (void)it;
    if (theme.background == BG_CANYON)
        set_bg("earth", "Earth Visualizer");
    else if (theme.background == BG_EARTH)
        set_bg("wave", "Visualizer Off");
    else
        set_bg("canyon", "Canyon Visualizer");
}

static void opt_nowplaying(Item *it)
{
    (void)it;
    panel_begin(NP.title ? NP.title : "Now Playing");
    panel_add(theme.background == BG_CANYON ? "Exit Canyon Visualizer" : "Open Canyon Visualizer",
              theme.background == BG_CANYON, toggle_canyon, NULL, 0);
    panel_add(theme.background == BG_EARTH ? "Exit Earth Visualizer" : "Open Earth Visualizer",
              theme.background == BG_EARTH, toggle_earth, NULL, 0);
    if (NP.active) {
        bool playing = !g_strcmp0(NP.status, "Playing");
        panel_add(playing ? "Pause" : "Play", false, act_player_cmd, "PlayPause", 0);
        panel_add("Next Track", false, act_player_cmd, "Next", 0);
        panel_add("Previous Track", false, act_player_cmd, "Previous", 0);
    }
    panel_show();
}

static void act_canyon(Item *it) { (void)it; toggle_canyon(NULL, 0); }
static void act_earth(Item *it) { (void)it; toggle_earth(NULL, 0); }

static void opt_canyon(Item *it)
{
    (void)it;
    const char *cur = theme.canyon_preset ? theme.canyon_preset : "Blue02";
    int count = vis_canyon_preset_count();
    panel_begin("Canyon Visualizer");
    panel_add(theme.background == BG_CANYON ? "Disable Visualizer" : "Enable Visualizer",
              theme.background == BG_CANYON, toggle_canyon, NULL, 0);
    panel_add("Auto on Music (Canyon)",
              theme.visualizer_auto && !theme.visualizer_auto_earth,
              set_auto, "canyon", (theme.visualizer_auto && !theme.visualizer_auto_earth) ? 0 : 1);
    for (int i = 0; i < count; i++) {
        const char *name = vis_canyon_preset_name(i);
        if (name)
            panel_add(name, !g_strcmp0(cur, name), set_canyon_preset, name, 0);
    }
    panel_show();
}

static void opt_earth(Item *it)
{
    (void)it;
    const char *cur = theme.earth_view ? theme.earth_view : "0";
    int count = vis_earth_preset_count();
    panel_begin("Earth Visualizer");
    panel_add(theme.background == BG_EARTH ? "Disable Visualizer" : "Enable Visualizer",
              theme.background == BG_EARTH, toggle_earth, NULL, 0);
    panel_add("Auto on Music (Earth)",
              theme.visualizer_auto && theme.visualizer_auto_earth,
              set_auto, "earth", (theme.visualizer_auto && theme.visualizer_auto_earth) ? 0 : 1);
    for (int i = 0; i < count; i++) {
        const char *name = vis_earth_preset_name(i);
        if (name)
            panel_add(name, !g_strcmp0(cur, name), set_earth_view, name, 0);
    }
    panel_show();
}

void nowplaying_init(void)
{
    if (NP.bus)
        return;
    NP.bus = g_bus_get_sync(G_BUS_TYPE_SESSION, NULL, NULL);
    if (NP.bus)
        refresh();
}

static void fmt_time(char *buf, size_t sz, gint64 us)
{
    if (us < 0)
        us = 0;
    int total = (int)(us / 1000000);
    g_snprintf(buf, sz, "%d:%02d", total / 60, total % 60);
}

static void push_card(void)
{
    bool playing = !g_strcmp0(NP.status, "Playing");
    bool paused = !g_strcmp0(NP.status, "Paused");
    if (!NP.active || !NP.title || !*NP.title || (!playing && !paused)) {
        notify_card_clear("music");
        return;
    }
    gint64 cur = NP.pos_us;
    if (playing && NP.pos_at > 0)
        cur += (gint64)((app.now - NP.pos_at) * 1000000.0);
    if (NP.length_us > 0 && cur > NP.length_us)
        cur = NP.length_us;
    char t_cur[16] = "", t_tot[16] = "";
    bool has_prog = NP.length_us > 0;
    if (has_prog) {
        fmt_time(t_cur, sizeof t_cur, cur);
        fmt_time(t_tot, sizeof t_tot, NP.length_us);
    }
    NotifyCard card = {
        .id = "music",
        .title = NP.title,
        .sub = (NP.artist && *NP.artist) ? NP.artist : (playing ? "Playing" : "Paused"),
        .art_path = NP.art_path,
        .fallback = "file-music",
        .has_progress = has_prog,
        .progress = has_prog ? (float)((double)cur / (double)NP.length_us) : 0.0f,
        .time_left = has_prog ? t_cur : NULL,
        .time_right = has_prog ? t_tot : NULL,
    };
    notify_card_set(&card);
}

void nowplaying_tick(void)
{
    static int tick;
    if (!NP.bus)
        return;
    if (++tick % 2 == 0 && !refreshing)
        refresh();
    push_card();
}

bool nowplaying_is_playing(void)
{
    return NP.active && !g_strcmp0(NP.status, "Playing");
}

void nowplaying_skip(int dir)
{
    if (!NP.active || !dir)
        return;
    mpris_call(dir > 0 ? "Next" : "Previous");
    g_timeout_add(150, refresh_once_cb, NULL);
}

void nowplaying_add_items(Level *l)
{
    if (NP.active && NP.title && *NP.title) {
        char *sub = NULL;
        const char *st = !g_strcmp0(NP.status, "Playing") ? "Playing"
                         : !g_strcmp0(NP.status, "Paused") ? "Paused" : "";
        if (NP.artist && *NP.artist && NP.album && *NP.album)
            sub = g_strdup_printf("%s - %s (%s)", NP.artist, NP.album, st);
        else if (NP.artist && *NP.artist)
            sub = g_strdup_printf("%s (%s)", NP.artist, st);
        else
            sub = g_strdup(st);
        Item *it = ui_item(l, "nowplaying", NP.title, sub);
        it->activate = act_nowplaying;
        it->options = opt_nowplaying;
        if (NP.art_path && g_file_test(NP.art_path, G_FILE_TEST_EXISTS))
            item_icon(it, IMG_PHOTO, NP.art_path, "file-music");
        else
            item_icon(it, IMG_BUILTIN, "file-music", "music");
        g_free(sub);
    }

    const char *canyon_sub = theme.background == BG_CANYON
                             ? (theme.canyon_preset ? theme.canyon_preset : "Blue02")
                             : (theme.visualizer_auto && !theme.visualizer_auto_earth)
                               ? "Auto on Music"
                               : "Audio-reactive landscape visualizer";
    Item *canyon = ui_item(l, "visualizer", "Canyon Visualizer", canyon_sub);
    canyon->activate = act_canyon;
    canyon->options = opt_canyon;
    item_icon(canyon, IMG_BUILTIN, "music", NULL);

    const char *earth_sub = theme.background == BG_EARTH
                            ? (theme.earth_view ? theme.earth_view : "0")
                            : (theme.visualizer_auto && theme.visualizer_auto_earth)
                              ? "Auto on Music"
                              : "PS3 Earth from orbit (Gaia)";
    Item *earth = ui_item(l, "earth", "Earth Visualizer", earth_sub);
    earth->activate = act_earth;
    earth->options = opt_earth;
    item_icon(earth, IMG_BUILTIN, "music", NULL);
}
