#include "images.h"
#ifdef __APPLE__
#include "apps_mac.h"
#endif
#include "anim.h"
#include "app.h"
#include "icons.h"
#include "metrics.h"
#include "util.h"
#include <cairo.h>
#include <librsvg/rsvg.h>
#include <math.h>
#include <setjmp.h>
#include <stdio.h>
#include <string.h>
#include <jpeglib.h>

#define MAX_PIXELS (120 * 1000 * 1000) /* refuse larger pictures */
#define CACHE_BYTES (160 * 1024 * 1024)

typedef enum { ST_LOADING, ST_READY, ST_FAILED } State;

typedef struct {
    char *key, *name;
    ImgKind kind;
    int px;
    State state;
    double used;
    int wanted;             /* atomic: last request, in ms */
    /* written by the worker */
    uint8_t *data, *glow_data;
    int w, h, gw, gh, pad;  /* w, h include the border */
    bool skipped;
    /* main thread */
    Tex tex, glow;
    double ready_at;
} Image;

static GHashTable *cache;
static int loading;
static size_t bytes;

static int ms_now(void) { return (int)(g_get_monotonic_time() / 1000 & 0x7fffffff); }

/* ---- decoders (worker threads) ---------------------------------------- */

struct jerr { struct jpeg_error_mgr m; jmp_buf jump; };

static void jpeg_fail(j_common_ptr c) { longjmp(((struct jerr *)c->err)->jump, 1); }
static void jpeg_quiet(j_common_ptr c) { (void)c; }

/* EXIF orientation (1..8) from the APP1 marker; 1 when there is none. */
static int exif_orientation(const uint8_t *d, unsigned n)
{
    if (n < 14 || memcmp(d, "Exif\0\0", 6))
        return 1;
    d += 6;
    n -= 6;
    bool le = d[0] == 'I';
#define R16(o) (unsigned)(le ? d[o] | d[(o) + 1] << 8 : d[o] << 8 | d[(o) + 1])
#define R32(o) (le ? R16(o) | R16((o) + 2) << 16 : R16(o) << 16 | R16((o) + 2))
    unsigned ifd = R32(4);
    if (ifd > n - 2)
        return 1;
    unsigned count = R16(ifd);
    for (unsigned i = 0; i < count; i++) {
        unsigned e = ifd + 2 + i * 12;
        if (e + 12 > n)
            break;
        if (R16(e) == 0x0112) {
            unsigned v = R16(e + 8);
            return v >= 1 && v <= 8 ? (int)v : 1;
        }
    }
#undef R16
#undef R32
    return 1;
}

static cairo_surface_t *load_jpeg(FILE *f, int want, int *orient)
{
    struct jpeg_decompress_struct c;
    struct jerr err;
    cairo_surface_t *volatile s = NULL;
    c.err = jpeg_std_error(&err.m);
    err.m.error_exit = jpeg_fail;
    err.m.output_message = jpeg_quiet;
    if (setjmp(err.jump)) {
        jpeg_destroy_decompress(&c);
        if (s)
            cairo_surface_destroy(s);
        return NULL;
    }
    jpeg_create_decompress(&c);
    jpeg_stdio_src(&c, f);
    jpeg_save_markers(&c, JPEG_APP0 + 1, 0xffff);
    jpeg_read_header(&c, TRUE);
    for (jpeg_saved_marker_ptr m = c.marker_list; m; m = m->next)
        if (m->marker == JPEG_APP0 + 1 && *orient == 1)
            *orient = exif_orientation(m->data, m->data_length);
    /* Decode at 1/8 .. 1/1 size: much faster for thumbnails. */
    c.scale_num = 1;
    c.scale_denom = 8;
    while (c.scale_denom > 1 &&
           (int)(MAX(c.image_width, c.image_height) / c.scale_denom) < want)
        c.scale_denom /= 2;
    c.out_color_space = JCS_EXT_BGRX;
    c.dct_method = JDCT_IFAST;
    jpeg_calc_output_dimensions(&c);
    if ((guint64)c.output_width * c.output_height > MAX_PIXELS)
        longjmp(err.jump, 1);
    s = cairo_image_surface_create(CAIRO_FORMAT_RGB24, c.output_width, c.output_height);
    if (cairo_surface_status(s) != CAIRO_STATUS_SUCCESS)
        longjmp(err.jump, 1);
    jpeg_start_decompress(&c);
    uint8_t *px = cairo_image_surface_get_data(s);
    int stride = cairo_image_surface_get_stride(s);
    while (c.output_scanline < c.output_height) {
        JSAMPROW row = px + (size_t)c.output_scanline * stride;
        jpeg_read_scanlines(&c, &row, 1);
    }
    jpeg_finish_decompress(&c);
    jpeg_destroy_decompress(&c);
    cairo_surface_mark_dirty(s);
    return s;
}

static cairo_surface_t *load_svg(RsvgHandle *h, int want)
{
    double w = 1, hgt = 1;
    gboolean hw, hh, hv;
    RsvgLength lw, lh;
    RsvgRectangle vb;
    rsvg_handle_get_intrinsic_dimensions(h, &hw, &lw, &hh, &lh, &hv, &vb);
    if (hv && vb.width > 0 && vb.height > 0) {
        w = vb.width;
        hgt = vb.height;
    } else if (rsvg_handle_get_intrinsic_size_in_pixels(h, &w, &hgt) && w > 0 && hgt > 0) {
        ;
    } else {
        w = hgt = 1;
    }
    double k = want / MAX(w, hgt);
    int pw = MAX(1, lround(w * k)), ph = MAX(1, lround(hgt * k));
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, pw, ph);
    cairo_t *cr = cairo_create(s);
    RsvgRectangle to = {0, 0, pw, ph};
    bool ok = rsvg_handle_render_document(h, cr, &to, NULL);
    cairo_destroy(cr);
    if (!ok) {
        cairo_surface_destroy(s);
        return NULL;
    }
    return s;
}

static cairo_surface_t *load_file(const char *path, int want, int *orient)
{
    uint8_t head[32] = {0};
    FILE *f = fopen(path, "rbe");
    if (!f)
        return NULL;
    size_t n = fread(head, 1, sizeof head, f);
    rewind(f);
    cairo_surface_t *s = NULL;
    if (n >= 24 && !memcmp(head, "\x89PNG\r\n\x1a\n", 8)) {
        guint64 w = (guint64)head[16] << 24 | head[17] << 16 | head[18] << 8 | head[19];
        guint64 h = (guint64)head[20] << 24 | head[21] << 16 | head[22] << 8 | head[23];
        fclose(f);
        if (w * h > MAX_PIXELS)
            return NULL;
        s = cairo_image_surface_create_from_png(path);
    } else if (n > 3 && head[0] == 0xFF && head[1] == 0xD8) {
        s = load_jpeg(f, want, orient);
        fclose(f);
    } else {
        fclose(f);
        if (!g_str_has_suffix(path, ".svg") && !g_str_has_suffix(path, ".svgz"))
            return NULL;
        RsvgHandle *h = rsvg_handle_new_from_file(path, NULL);
        if (h) {
            s = load_svg(h, want);
            g_object_unref(h);
        }
    }
    if (s && cairo_surface_status(s) != CAIRO_STATUS_SUCCESS) {
        cairo_surface_destroy(s);
        s = NULL;
    }
    return s;
}

static float clamp1(float v) { return v < 0 ? 0 : v > 1 ? 1 : v; }

/* ---- finishing -------------------------------------------------------- */

/* Gives a flat white shape a soft, rounded, lit-from-above surface. */
static void gloss(uint8_t *d, int w, int h, int stride)
{
    uint8_t *m = g_malloc((size_t)w * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            m[y * w + x] = d[y * stride + x * 4 + 3];
    int r = MAX(1, h / 44);
    blur_a8(m, w, h, r);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            uint8_t *p = d + y * stride + x * 4;
            if (!p[3])
                continue;
            int up = y >= r ? m[(y - r) * w + x] : 0;
            int down = y + r < h ? m[(y + r) * w + x] : 0;
            float bevel = (down - up) / 255.0f;               /* + on upper edges */
            float v = (float)y / h;
            float body = 0.97f - 0.17f * v;
            float shine = v < 0.5f ? 0.05f * (1 - v * 2) : 0; /* upper half */
            float l = clamp1(body + shine + bevel * 0.30f);
            float cool = clamp1(l + 0.035f * v);              /* bluish shade */
            p[0] = p[3] * cool;
            p[1] = p[3] * (l + (cool - l) * 0.4f);
            p[2] = p[3] * l;
        }
    g_free(m);
}

/* Scales, turns, adds border, shadow and a separate glow. */
static void finish(Image *im, cairo_surface_t *src, int orient, bool own_style)
{
    int sw = cairo_image_surface_get_width(src), sh = cairo_image_surface_get_height(src);
    bool turned = orient >= 5;
    int ow = turned ? sh : sw, oh = turned ? sw : sh;
    double k = (double)im->px / MAX(ow, oh);
    if (im->kind == IMG_BUILTIN || im->kind == IMG_THEME)
        k = MIN(k, 3); /* do not blow tiny icons up into mush */
    bool plain = im->kind == IMG_WALLPAPER;
    if (plain)
        k = MIN(k, 1);
    int cw = MAX(1, lround(ow * k)), ch = MAX(1, lround(oh * k));
    int pad = plain ? 0 : (int)ceil(im->px * 0.16) + 2;
    im->pad = pad;
    im->w = cw + 2 * pad;
    im->h = ch + 2 * pad;
    cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, im->w, im->h);
    cairo_t *cr = cairo_create(s);
    cairo_translate(cr, im->w / 2.0, im->h / 2.0);
    static const int turn[9] = {0, 0, 0, 2, 2, 1, 1, 3, 3}; /* quarter turns */
    cairo_rotate(cr, turn[orient] * M_PI / 2);
    if (orient == 2 || orient == 4 || orient == 5 || orient == 7)
        cairo_scale(cr, -1, 1);
    cairo_scale(cr, k, k);
    cairo_translate(cr, -sw / 2.0, -sh / 2.0);
    cairo_set_source_surface(cr, src, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_GOOD);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(s);
    uint8_t *d = cairo_image_surface_get_data(s);
    int stride = cairo_image_surface_get_stride(s), w = im->w, h = im->h;
    if (own_style)
        gloss(d, w, h, stride);

    if (plain) {
        im->data = g_malloc((size_t)w * h * 4);
        for (int y = 0; y < h; y++)
            memcpy(im->data + (size_t)y * w * 4, d + (size_t)y * stride, (size_t)w * 4);
        cairo_surface_destroy(s);
        return;
    }
    uint8_t *a = g_malloc((size_t)w * h);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++)
            a[y * w + x] = d[y * stride + x * 4 + 3];
    /* glow at half size */
    im->gw = (w + 1) / 2;
    im->gh = (h + 1) / 2;
    uint8_t *g = g_malloc((size_t)im->gw * im->gh);
    for (int y = 0; y < im->gh; y++)
        for (int x = 0; x < im->gw; x++)
            g[y * im->gw + x] = a[MIN(y * 2, h - 1) * w + MIN(x * 2, w - 1)];
    blur_a8(g, im->gw, im->gh, MAX(1, pad / 7));
    im->glow_data = g_malloc((size_t)im->gw * im->gh * 4);
    for (int i = 0; i < im->gw * im->gh; i++)
        memset(im->glow_data + i * 4, g[i], 4);
    g_free(g);
    /* shadow */
    int off = MAX(1, im->px / 48);
    blur_a8(a, w, h, MAX(1, im->px / 40));
    im->data = g_malloc((size_t)w * h * 4);
    for (int y = 0; y < h; y++)
        for (int x = 0; x < w; x++) {
            const uint8_t *p = d + y * stride + x * 4;
            uint8_t *o = im->data + ((size_t)y * w + x) * 4;
            int b = y >= off ? a[(y - off) * w + x] * 120 / 255 : 0;
            o[0] = p[0], o[1] = p[1], o[2] = p[2];
            o[3] = p[3] + b * (255 - p[3]) / 255;
        }
    g_free(a);
    cairo_surface_destroy(s);
}

/* freedesktop.org thumbnail made earlier by some file manager. */
static char *cached_thumbnail(const char *path)
{
    char *uri = g_filename_to_uri(path, NULL, NULL);
    if (!uri)
        return NULL;
    char *md5 = g_compute_checksum_for_string(G_CHECKSUM_MD5, uri, -1);
    char *file = g_strconcat(md5, ".png", NULL), *hit = NULL;
    const char *sizes[] = {"x-large", "large", "xx-large", "normal"};
    for (unsigned i = 0; i < G_N_ELEMENTS(sizes) && !hit; i++) {
        char *p = g_build_filename(g_get_user_cache_dir(), "thumbnails", sizes[i], file, NULL);
        if (g_file_test(p, G_FILE_TEST_EXISTS))
            hit = p;
        else
            g_free(p);
    }
    g_free(uri);
    g_free(md5);
    g_free(file);
    return hit;
}

static void load_work(void *data)
{
    Image *im = data;
    /* Scrolled past long ago: do not waste time on it. */
    if (im->kind != IMG_BUILTIN && ms_now() - g_atomic_int_get(&im->wanted) > 1500) {
        im->skipped = true;
        return;
    }
    int orient = 1;
    bool own = false;
    cairo_surface_t *s = NULL;
    char *path = NULL;
    switch (im->kind) {
    case IMG_BUILTIN:
        if (icon_role(im->name)) {
            char *p = asset_role(icon_role(im->name));
            if (p)
                s = load_file(p, im->px, &orient);
            g_free(p);
        }
        if (!s && icon_svg(im->name)) {
            char *doc = g_strdup_printf("<svg xmlns='http://www.w3.org/2000/svg' "
                "viewBox='%s' fill='#fff'>%s</svg>",
                icon_is_mark(im->name) ? "0 0 64 64" : "-15 -15 94 94", icon_svg(im->name));
            RsvgHandle *h = rsvg_handle_new_from_data((const guint8 *)doc, strlen(doc), NULL);
            if (h) {
                s = load_svg(h, im->px);
                g_object_unref(h);
            }
            g_free(doc);
            own = true;
        }
        break;
    case IMG_THEME:
        path = icontheme_find(im->name, im->px);
        break;
    case IMG_PHOTO:
    case IMG_WALLPAPER:
        path = g_strdup(im->name);
        break;
    case IMG_VIDEO:
        path = cached_thumbnail(im->name);
        break;
    case IMG_NONE:
        break;
    }
#ifdef __APPLE__
    if (path && im->kind == IMG_THEME && g_str_has_suffix(path, ".app"))
        s = apps_mac_icon(path, im->px);
    else
#endif
    if (path)
        s = load_file(path, im->px, &orient);
    g_free(path);
    if (s) {
        finish(im, s, orient, own);
        cairo_surface_destroy(s);
    }
}

/* ---- main thread ------------------------------------------------------ */

static void image_free(void *p)
{
    Image *im = p;
    gfx_free(&im->tex);
    gfx_free(&im->glow);
    g_free(im->data);
    g_free(im->glow_data);
    g_free(im->key);
    g_free(im->name);
    g_free(im);
}

static void load_done(void *data)
{
    Image *im = data;
    loading--;
    if (im->skipped) {
        g_hash_table_remove(cache, im->key);
        return;
    }
    if (!im->data) {
        im->state = ST_FAILED;
        return;
    }
    im->state = ST_READY;
    im->ready_at = app.now;
}

static Image *image_get(ImgKind kind, const char *name, int px)
{
    if (!cache)
        cache = g_hash_table_new_full(g_str_hash, g_str_equal, NULL, image_free);
    char key[64 + 4096];
    g_snprintf(key, sizeof key, "%d:%d:%s", kind, px, name);
    Image *im = g_hash_table_lookup(cache, key);
    if (!im) {
        im = g_new0(Image, 1);
        im->key = g_strdup(key);
        im->name = g_strdup(name);
        im->kind = kind;
        im->px = px;
        im->wanted = ms_now();
        g_hash_table_insert(cache, im->key, im);
        loading++;
        job_run(load_work, load_done, im);
    }
    im->used = app.now;
    if (im->state == ST_LOADING)
        g_atomic_int_set(&im->wanted, ms_now());
    if (im->state == ST_READY && !im->tex.id) {
        im->tex = gfx_upload(im->data, im->w, im->h, im->w * 4, true);
        if (im->glow_data)
            im->glow = gfx_upload(im->glow_data, im->gw, im->gh, im->gw * 4, false);
        bytes += (size_t)im->w * im->h * 4;
        g_clear_pointer(&im->data, g_free);
        g_clear_pointer(&im->glow_data, g_free);
    }
    return im;
}

/* Sizes at which icons rest. Each gets a texture of exactly that size, so
 * that nothing is resampled while it stands still; motion between two rest
 * sizes uses the larger one. */
static int rest[24], n_rest;

void image_set_sizes(const float *sizes, int n)
{
    n_rest = MIN(n, (int)G_N_ELEMENTS(rest));
    for (int i = 0; i < n_rest; i++)
        rest[i] = MAX(8, (int)lroundf(sizes[i]));
}

static int raster_size(float size)
{
    int best = 0;
    for (int i = 0; i < n_rest; i++)
        if (rest[i] >= size - 0.6f && (!best || rest[i] < best))
            best = rest[i];
    return best ? best : MIN(1024, (int)ceilf(size));
}

/* The same picture in another size that is ready, so that an icon does not
 * vanish for a moment when it needs a new size. */
static Image *image_other_size(ImgKind kind, const char *name)
{
    for (int i = 0; i < n_rest; i++) {
        char key[64 + 4096];
        g_snprintf(key, sizeof key, "%d:%d:%s", kind, rest[i], name);
        Image *im = g_hash_table_lookup(cache, key);
        if (im && im->state == ST_READY && im->tex.id) {
            im->used = app.now;
            return im;
        }
    }
    return NULL;
}

float image_draw(const IconRef *ref, float cx, float cy, float size, Color c, float glow)
{
    return image_draw_in(ref, cx, cy, size, size, c, glow);
}

float image_draw_in(const IconRef *ref, float cx, float cy, float bw, float bh, Color c, float glow)
{
    float size = fminf(bw, bh); /* of the stand-in */
    if (ref->kind == IMG_NONE || !ref->name || c.a <= 0.002f)
        return 0;
    int px = raster_size(fmaxf(bw, bh));
    Image *im = image_get(ref->kind, ref->name, px);
    if (im->state == ST_LOADING) {
        Image *other = image_other_size(ref->kind, ref->name);
        im = other ? other : im;
    }
    if (im->state != ST_READY) {
        if (ref->fallback && !(ref->kind == IMG_BUILTIN && !strcmp(ref->name, ref->fallback))) {
            float a = im->state == ST_LOADING ? 0.35f : 1;
            image_draw_builtin(ref->fallback, cx, cy, size, (Color){c.r, c.g, c.b, c.a * a}, glow);
        }
        return size / 2;
    }
    float k = fminf(bw / (im->w - 2 * im->pad), bh / (im->h - 2 * im->pad));
    if (ref->kind == IMG_PHOTO || ref->kind == IMG_VIDEO) {
        float in = clamp01((float)(app.now - im->ready_at) / M.PICTURE_FADE_S);
        if (in < 1 && ref->fallback)
            image_draw_builtin(ref->fallback, cx, cy, size, (Color){c.r, c.g, c.b, c.a * (1 - in)}, 0);
        c.a *= in;
    }
    float w = im->w * k, h = im->h * k;
    float x = cx - w / 2, y = cy - h / 2;
    if (fabsf(k - 1) * im->px < 0.6f) { /* at rest: one texel per pixel */
        w = im->w;
        h = im->h;
        x = roundf(cx - w / 2);
        y = roundf(cy - h / 2);
    }
    if (glow > 0.002f)
        gfx_tex(&im->glow, x, y, w, h, (Color){1, 1, 1, glow * c.a});
    gfx_tex(&im->tex, x, y, w, h, c);
    return w / 2 - im->pad * k;
}

void image_draw_builtin(const char *name, float cx, float cy, float size, Color c, float glow)
{
    IconRef r = {.kind = IMG_BUILTIN, .name = (char *)name};
    image_draw(&r, cx, cy, size, c, glow);
}

void image_prefetch(const char *const *names, float size)
{
    for (; *names; names++)
        image_get(IMG_BUILTIN, *names, raster_size(size));
}

/* ---- plain asset textures ---- */

const Tex *asset_tex(const char *role)
{
    static GHashTable *seen;
    if (!seen)
        seen = g_hash_table_new(g_str_hash, g_str_equal);
    Tex *t = g_hash_table_lookup(seen, role);
    if (t)
        return t->id ? t : NULL;
    t = g_new0(Tex, 1);
    g_hash_table_insert(seen, g_strdup(role), t);
    char *path = asset_role(role);
    cairo_surface_t *raw = path ? cairo_image_surface_create_from_png(path) : NULL;
    if (raw && cairo_surface_status(raw) == CAIRO_STATUS_SUCCESS) {
        /* Opaque PNGs load as RGB24, whose alpha byte is undefined. */
        int w = cairo_image_surface_get_width(raw), h = cairo_image_surface_get_height(raw);
        cairo_surface_t *s = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
        cairo_t *cr = cairo_create(s);
        cairo_set_source_surface(cr, raw, 0, 0);
        cairo_paint(cr);
        cairo_destroy(cr);
        cairo_surface_flush(s);
        *t = gfx_upload(cairo_image_surface_get_data(s), w, h, cairo_image_surface_get_stride(s),
                        false);
        cairo_surface_destroy(s);
    }
    if (raw)
        cairo_surface_destroy(raw);
    g_free(path);
    return t->id ? t : NULL;
}

const Tex *image_wallpaper(const char *path, int px)
{
    Image *im = image_get(IMG_WALLPAPER, path, px);
    return im->state == ST_READY ? &im->tex : NULL;
}

int images_loading(void) { return loading; }

static gboolean stale(void *k, void *v, void *u)
{
    (void)k, (void)u;
    Image *im = v;
    if (im->state == ST_LOADING || im->kind == IMG_BUILTIN || app.now - im->used < 5)
        return FALSE;
    if (im->tex.id)
        bytes -= (size_t)im->w * im->h * 4;
    return TRUE;
}

void image_collect(double now)
{
    static double last;
    if (!cache || now - last < 2)
        return;
    last = now;
    if (bytes > CACHE_BYTES || g_hash_table_size(cache) > 600)
        g_hash_table_foreach_remove(cache, stale, NULL);
}
