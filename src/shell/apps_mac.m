#define IconRef CarbonIconRef /* images.h has another one */
#import <AppKit/AppKit.h>
#undef IconRef
#include "apps_mac.h"
#include "apps.h"
#include <string.h>

/* The value for Exec=: open, then the target in quotes. */
static char *open_line(const char *target)
{
    GString *s = g_string_new("/usr/bin/open \"");
    for (const char *p = target; *p; p++) {
        if (strchr("\"`$\\", *p))
            g_string_append_c(s, '\\');
        g_string_append_c(s, *p);
    }
    g_string_append_c(s, '"');
    return g_string_free(s, FALSE);
}

/* ---- Steam ------------------------------------------------------------ */

static NSString *steam_root(void)
{
    return [NSHomeDirectory() stringByAppendingPathComponent:@"Library/Application Support/Steam"];
}

/* Every value of "key" in one of Steam's text files. */
static NSArray<NSString *> *vdf_values(NSString *file, NSString *key)
{
    NSMutableArray *out = [NSMutableArray array];
    NSString *text = [NSString stringWithContentsOfFile:file encoding:NSUTF8StringEncoding error:nil];
    if (!text)
        return out;
    NSString *pat = [NSString stringWithFormat:@"\"%@\"[ \\t]+\"((?:[^\"\\\\]|\\\\.)*)\"", key];
    NSRegularExpression *re = [NSRegularExpression regularExpressionWithPattern:pat
        options:NSRegularExpressionCaseInsensitive error:nil];
    for (NSTextCheckingResult *m in [re matchesInString:text options:0 range:NSMakeRange(0, text.length)]) {
        NSString *v = [text substringWithRange:[m rangeAtIndex:1]];
        v = [v stringByReplacingOccurrencesOfString:@"\\\"" withString:@"\""];
        [out addObject:[v stringByReplacingOccurrencesOfString:@"\\\\" withString:@"\\"]];
    }
    return out;
}

static bool digits(NSString *s)
{
    return s.length && s.length < 12 &&
           [s rangeOfCharacterFromSet:[NSCharacterSet characterSetWithCharactersInString:@"0123456789"].invertedSet]
                   .location == NSNotFound;
}

/* The wide picture: header.jpg, or in newer folders HASH/library_header.jpg. */
static NSString *steam_art(NSString *app)
{
    NSString *dir = [steam_root() stringByAppendingFormat:@"/appcache/librarycache/%@", app];
    NSString *old = [dir stringByAppendingPathComponent:@"header.jpg"];
    NSFileManager *fm = NSFileManager.defaultManager;
    if ([fm fileExistsAtPath:old])
        return old;
    for (NSString *n in [fm contentsOfDirectoryAtPath:dir error:nil])
        for (NSString *file in @[@"library_header.jpg", @"header.jpg"]) {
            NSString *p = [[dir stringByAppendingPathComponent:n] stringByAppendingPathComponent:file];
            if ([fm fileExistsAtPath:p])
                return p;
        }
    return nil;
}

static void steam_game(NSString *file, NSMutableSet *seen, GPtrArray *out)
{
    NSString *app = vdf_values(file, @"appid").firstObject, *name = vdf_values(file, @"name").firstObject;
    int state = vdf_values(file, @"StateFlags").firstObject.intValue;
    if (!app || !name.length || !digits(app) || !(state & 4) || [seen containsObject:app]) /* 4: installed */
        return;
    if ([app isEqual:@"228980"] || [name hasPrefix:@"Proton "] || [name hasPrefix:@"Steam Linux Runtime"])
        return; /* parts of Steam, not games */
    [seen addObject:app];
    DesktopApp *a = g_new0(DesktopApp, 1);
    a->id = g_strdup_printf("steam-%s", app.UTF8String);
    a->name = g_strdup(name.UTF8String);
    a->comment = g_strdup("Steam");
    a->file = g_strdup(file.fileSystemRepresentation);
    a->column = COL_GAME;
    char *url = g_strdup_printf("steam://rungameid/%s", app.UTF8String);
    a->exec = open_line(url);
    g_free(url);
    NSString *art = steam_art(app);
    if (art) {
        a->icon = g_strdup(art.fileSystemRepresentation);
        a->picture = true;
    }
    g_ptr_array_add(out, a);
}

static void steam_scan(NSMutableSet *seen, GPtrArray *out)
{
    NSString *own = [steam_root() stringByAppendingPathComponent:@"steamapps"];
    NSMutableOrderedSet *dirs = [NSMutableOrderedSet orderedSetWithObject:own];
    for (NSString *p in vdf_values([own stringByAppendingPathComponent:@"libraryfolders.vdf"], @"path"))
        [dirs addObject:[p stringByAppendingPathComponent:@"steamapps"]];
    for (NSString *d in dirs)
        for (NSString *n in [NSFileManager.defaultManager contentsOfDirectoryAtPath:d error:nil])
            if ([n hasPrefix:@"appmanifest_"] && [n hasSuffix:@".acf"])
                steam_game([d stringByAppendingPathComponent:n], seen, out);
}

/* The number of the game, when an application is only Steam's shortcut to it. */
static NSString *steam_shortcut(NSString *app, NSDictionary *info)
{
    if (![info[@"CFBundleExecutable"] isEqual:@"run.sh"])
        return nil;
    NSString *text = [NSString stringWithContentsOfFile:[app stringByAppendingPathComponent:@"Contents/MacOS/run.sh"]
                                               encoding:NSUTF8StringEncoding error:nil];
    NSRange at = text ? [text rangeOfString:@"steam://run/"] : NSMakeRange(NSNotFound, 0);
    if (at.location == NSNotFound)
        return nil;
    NSScanner *s = [NSScanner scannerWithString:[text substringFromIndex:NSMaxRange(at)]];
    NSString *n = nil;
    [s scanCharactersFromSet:NSCharacterSet.decimalDigitCharacterSet intoString:&n];
    return n;
}

/* ---- applications ----------------------------------------------------- */

/* Programs that do not say what they are, or say something of little use here. */
static const struct { const char *id; Column column; } known[] = {
    {"com.valvesoftware.steam", COL_GAME}, {"com.dosbox.dosbox", COL_GAME},
    {"net.rpcs3.rpcs3", COL_GAME}, {"net.pcsx2.pcsx2", COL_GAME},
    {"com.github.stenzek.duckstation", COL_GAME}, {"org.dolphin-emu.dolphin", COL_GAME},
    {"tv.plex.desktop", COL_VIDEO}, {"com.obsproject.obs-studio", COL_VIDEO},
    {"com.apple.PhotoBooth", COL_PHOTO}, {"com.apple.Preview", COL_PHOTO},
    {"com.apple.podcasts", COL_MUSIC}, {"com.apple.VoiceMemos", COL_MUSIC},
    {"org.blenderfoundation.blender", COL_PHOTO}, {"com.apple.systempreferences", COL_SETTINGS},
};

static Column column_of(NSString *app, NSString *bundle, NSString *kind)
{
    for (unsigned i = 0; bundle && i < G_N_ELEMENTS(known); i++)
        if (!g_ascii_strcasecmp(bundle.UTF8String, known[i].id))
            return known[i].column;
    kind = [kind stringByReplacingOccurrencesOfString:@"public.app-category." withString:@""];
    if ([kind isEqual:@"games"] || [kind hasSuffix:@"-games"])
        return COL_GAME;
    if ([kind isEqual:@"photography"] || [kind isEqual:@"graphics-design"])
        return COL_PHOTO;
    if ([kind isEqual:@"video"] || [kind isEqual:@"entertainment"])
        return COL_VIDEO;
    if ([kind isEqual:@"music"])
        return COL_MUSIC;
    if ([app hasPrefix:@"/System/Applications/Utilities/"])
        return COL_SETTINGS;
    return COL_NETWORK;
}

/* It opens web pages, and is not one of the many that do so among other things. */
static bool is_browser(NSDictionary *info)
{
    bool web = false, pages = false;
    NSArray *urls = info[@"CFBundleURLTypes"], *docs = info[@"CFBundleDocumentTypes"];
    if ([urls isKindOfClass:NSArray.class])
        for (NSDictionary *u in urls)
            if ([u isKindOfClass:NSDictionary.class] && [u[@"CFBundleURLSchemes"] isKindOfClass:NSArray.class])
                web |= [u[@"CFBundleURLSchemes"] containsObject:@"https"];
    if ([docs isKindOfClass:NSArray.class])
        for (NSDictionary *d in docs)
            if ([d isKindOfClass:NSDictionary.class]) {
                NSArray *types = d[@"LSItemContentTypes"], *ext = d[@"CFBundleTypeExtensions"];
                pages |= [types isKindOfClass:NSArray.class] && [types containsObject:@"public.html"];
                pages |= [ext isKindOfClass:NSArray.class] && [ext containsObject:@"html"];
            }
    return web && pages;
}

static NSString *text_of(NSDictionary *info, NSString *key)
{
    id v = info[key];
    return [v isKindOfClass:NSString.class] ? v : nil;
}

static void add_app(NSString *path, NSMutableSet *steam, NSMutableSet *seen, GPtrArray *out)
{
    NSDictionary *info = [NSDictionary dictionaryWithContentsOfFile:
        [path stringByAppendingPathComponent:@"Contents/Info.plist"]]; /* none: from the iPhone */
    NSString *bundle = text_of(info, @"CFBundleIdentifier"), *shortcut = steam_shortcut(path, info);
    NSString *name = [NSFileManager.defaultManager displayNameAtPath:path];
    if ([name.pathExtension isEqual:@"app"])
        name = name.stringByDeletingPathExtension;
    NSString *key = [NSString stringWithFormat:@"%@/%@", bundle ?: path, name];
    if (!name.length || [bundle isEqual:@XMB_BUNDLE_ID] || [seen containsObject:key] ||
        (shortcut && [steam containsObject:shortcut]))
        return;
    [seen addObject:key];
    NSString *kind = text_of(info, @"LSApplicationCategoryType");
    DesktopApp *a = g_new0(DesktopApp, 1);
    a->file = g_strdup(path.fileSystemRepresentation);
    a->id = g_strdup(a->file);
    a->name = g_strdup(name.UTF8String);
    a->icon = g_strdup(a->file);
    a->exec = open_line(a->file);
    a->categories = g_strdup(kind.UTF8String);
    a->browser = is_browser(info);
    a->column = a->browser ? COL_NETWORK : shortcut ? COL_GAME : column_of(path, bundle, kind);
    if (a->browser && column_of(path, bundle, kind) == COL_VIDEO) { /* players that take addresses too */
        a->browser = false;
        a->column = COL_VIDEO;
    }
    g_ptr_array_add(out, a);
}

static void scan_dir(NSString *dir, int depth, NSMutableSet *steam, NSMutableSet *seen, GPtrArray *out)
{
    NSFileManager *fm = NSFileManager.defaultManager;
    for (NSString *n in [fm contentsOfDirectoryAtPath:dir error:nil]) {
        NSString *p = [dir stringByAppendingPathComponent:n];
        BOOL folder = NO;
        if ([n hasPrefix:@"."] || ![fm fileExistsAtPath:p isDirectory:&folder] || !folder)
            continue;
        if ([n.pathExtension isEqual:@"app"])
            @autoreleasepool { add_app(p, steam, seen, out); }
        else if (depth < 3)
            scan_dir(p, depth + 1, steam, seen, out);
    }
}

void apps_mac_scan(GPtrArray *out)
{
    @autoreleasepool {
        NSMutableSet *steam = [NSMutableSet set], *seen = [NSMutableSet set];
        steam_scan(steam, out);
        for (NSString *d in @[@"/Applications", [NSHomeDirectory() stringByAppendingPathComponent:@"Applications"],
                              @"/System/Applications"])
            scan_dir(d, 0, steam, seen, out);
    }
}

cairo_surface_t *apps_mac_icon(const char *app, int px)
{
    cairo_surface_t *s = NULL;
    @autoreleasepool {
        NSImage *icon = [NSWorkspace.sharedWorkspace iconForFile:
            [NSFileManager.defaultManager stringWithFileSystemRepresentation:app length:strlen(app)]];
        NSRect r = NSMakeRect(0, 0, px, px);
        CGImageRef img = [icon CGImageForProposedRect:&r context:nil hints:nil];
        s = img ? cairo_image_surface_create(CAIRO_FORMAT_ARGB32, px, px) : NULL;
        if (!s || cairo_surface_status(s) != CAIRO_STATUS_SUCCESS)
            return s;
        CGColorSpaceRef rgb = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
        CGContextRef c = CGBitmapContextCreate(cairo_image_surface_get_data(s), px, px, 8,
            cairo_image_surface_get_stride(s), rgb,
            (CGBitmapInfo)kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Host);
        if (c) {
            CGContextSetInterpolationQuality(c, kCGInterpolationHigh);
            CGContextDrawImage(c, CGRectMake(0, 0, px, px), img);
            CGContextRelease(c);
        }
        CGColorSpaceRelease(rgb);
        cairo_surface_mark_dirty(s);
    }
    return s;
}
