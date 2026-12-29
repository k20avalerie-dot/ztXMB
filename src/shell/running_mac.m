#define IconRef CarbonIconRef /* images.h has another one */
#import <AppKit/AppKit.h>
#undef IconRef
#include "running_mac.h"
#include "app.h"
#include "ui.h"
#include "util.h"
#include <string.h>

#define FORCE_AFTER_S 10

static NSRunningApplication *current;
static NSString *target;       /* the application that was started, when that is known */
static NSDate *since;          /* start of what was started; nil once the menu is back */

static NSString *real_path(NSString *p) { return p.stringByResolvingSymlinksInPath; }

static void show(NSRunningApplication *a)
{
    current = a;
    g_free(app.app_id);
    g_free(app.app_title);
    app.running = a != nil;
    app.app_id = g_strdup(a.bundleURL.path.UTF8String); /* also its icon */
    app.app_title = g_strdup(a.localizedName.UTF8String);
    ui_rebuild("cat:game");
}

/* Only what the menu started: Quit Game must never offer another program that the user
 * went to meanwhile. Steam and the emulators start programs we cannot name, but new ones. */
static bool ours(NSRunningApplication *a)
{
    if (!since || a.processIdentifier == getpid() || a.activationPolicy != NSApplicationActivationPolicyRegular)
        return false;
    if (target)
        return a.bundleURL && [real_path(a.bundleURL.path) isEqual:target];
    if ([a.bundleIdentifier isEqual:@"com.valvesoftware.steam"])
        return false; /* it is on the way to the game */
    return !a.launchDate || [a.launchDate compare:since] != NSOrderedAscending;
}

void running_mac_launched(const char *const *argv)
{
    since = [NSDate dateWithTimeIntervalSinceNow:-1];
    target = nil;
    if (!strcmp(argv[0], "/usr/bin/open") && argv[1] && g_str_has_suffix(argv[1], ".app"))
        target = real_path(@(argv[1]));
}

void running_mac_menu_front(void)
{
    since = nil;
    if (current.terminated)
        show(nil);
}

void running_mac_raise_menu(void)
{
    NSURL *me = NSBundle.mainBundle.bundleURL;
    if (![me.pathExtension isEqual:@"app"]) {
        [NSApp activateIgnoringOtherApps:YES];
        return;
    }
    /* A program in the background may not put itself in front; the system does it for us. */
    NSWorkspaceOpenConfiguration *c = [NSWorkspaceOpenConfiguration configuration];
    c.activates = YES;
    [NSWorkspace.sharedWorkspace openApplicationAtURL:me configuration:c completionHandler:nil];
}

static bool return_to_app(void)
{
    if (!current || current.terminated) {
        show(nil);
        return false;
    }
    since = [NSDate date]; /* a game may open another program */
    target = current.bundleURL ? real_path(current.bundleURL.path) : nil;
    [NSApp yieldActivationToApplication:current];
    [current activateWithOptions:NSApplicationActivateAllWindows];
    return true;
}

/* ---- ending it -------------------------------------------------------- */

static void force(const char *pid, int n)
{
    (void)n;
    if (current.processIdentifier == atoi(pid) && !current.terminated)
        [current forceTerminate];
}

static gboolean still_there(void *pid)
{
    if (current && !current.terminated && current.processIdentifier == GPOINTER_TO_INT(pid)) {
        char id[16];
        g_snprintf(id, sizeof id, "%d", GPOINTER_TO_INT(pid));
        dialog_confirm(app.app_title, "The software has not ended. It may be waiting for an answer in its own window.\n"
                       "Do you want to end it now? Data that is not saved will be lost.", NULL, force, id, 0);
    }
    return G_SOURCE_REMOVE;
}

static void close_app(void)
{
    if (!current || proc_pretend(ARGV("quit", app.app_title ? app.app_title : "")))
        return;
    [current terminate];
    g_timeout_add_seconds(FORCE_AFTER_S, still_there, GINT_TO_POINTER((int)current.processIdentifier));
}

void running_mac_init(void)
{
    app.close_active = close_app;
    app.return_to_app = return_to_app;
    NSNotificationCenter *c = NSWorkspace.sharedWorkspace.notificationCenter;
    [c addObserverForName:NSWorkspaceDidActivateApplicationNotification object:nil queue:NSOperationQueue.mainQueue
               usingBlock:^(NSNotification *n) {
        NSRunningApplication *a = n.userInfo[NSWorkspaceApplicationKey];
        if (ours(a))
            show(a);
    }];
    [c addObserverForName:NSWorkspaceDidTerminateApplicationNotification object:nil queue:NSOperationQueue.mainQueue
               usingBlock:^(NSNotification *n) {
        NSRunningApplication *a = n.userInfo[NSWorkspaceApplicationKey];
        if (current && a.processIdentifier == current.processIdentifier)
            show(nil);
    }];
}
