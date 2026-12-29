/* Battery, network and hardware names on macOS. */
#include "status_mac.h"
#include <IOKit/ps/IOPSKeys.h>
#include <IOKit/ps/IOPowerSources.h>
#include <SystemConfiguration/SystemConfiguration.h>
#include <mach/mach.h>
#include <sys/sysctl.h>
#include <time.h>

static int number(CFDictionaryRef d, const char *key)
{
    CFStringRef k = CFStringCreateWithCString(NULL, key, kCFStringEncodingUTF8);
    CFNumberRef n = CFDictionaryGetValue(d, k);
    int v = 0;
    if (n)
        CFNumberGetValue(n, kCFNumberIntType, &v);
    CFRelease(k);
    return v;
}

static void poll_battery(void)
{
    status.battery = -1;
    status.charging = false;
    CFTypeRef info = IOPSCopyPowerSourcesInfo();
    CFArrayRef all = info ? IOPSCopyPowerSourcesList(info) : NULL;
    for (CFIndex i = 0; all && i < CFArrayGetCount(all); i++) {
        CFDictionaryRef d = IOPSGetPowerSourceDescription(info, CFArrayGetValueAtIndex(all, i));
        CFStringRef type = d ? CFDictionaryGetValue(d, CFSTR(kIOPSTypeKey)) : NULL;
        int max = d ? number(d, kIOPSMaxCapacityKey) : 0;
        if (!type || !CFEqual(type, CFSTR(kIOPSInternalBatteryType)) || max <= 0)
            continue;
        status.battery = CLAMP(number(d, kIOPSCurrentCapacityKey) * 100 / max, 0, 100);
        status.charging = CFDictionaryGetValue(d, CFSTR(kIOPSIsChargingKey)) == kCFBooleanTrue;
    }
    if (all)
        CFRelease(all);
    if (info)
        CFRelease(info);
}

/* The interface that leads to the Internet, and whether it is Wi-Fi. */
static void poll_net(void)
{
    static SCDynamicStoreRef store;
    status.net = NET_NONE;
    if (!store)
        store = SCDynamicStoreCreate(NULL, CFSTR("ztxmb"), NULL, NULL);
    CFDictionaryRef global = NULL;
    CFStringRef keys[] = {CFSTR("State:/Network/Global/IPv4"), CFSTR("State:/Network/Global/IPv6")};
    for (int i = 0; store && !global && i < 2; i++)
        global = SCDynamicStoreCopyValue(store, keys[i]);
    if (!global)
        return;
    CFStringRef name = CFDictionaryGetValue(global, CFSTR("PrimaryInterface"));
    CFArrayRef all = SCNetworkInterfaceCopyAll();
    status.net = NET_WIRED;
    for (CFIndex i = 0; all && name && i < CFArrayGetCount(all); i++) {
        SCNetworkInterfaceRef n = CFArrayGetValueAtIndex(all, i);
        CFStringRef bsd = SCNetworkInterfaceGetBSDName(n), type = SCNetworkInterfaceGetInterfaceType(n);
        if (bsd && type && CFEqual(bsd, name) && CFEqual(type, kSCNetworkInterfaceTypeIEEE80211))
            status.net = NET_WIFI;
    }
    if (all)
        CFRelease(all);
    CFRelease(global);
}

void status_poll(void)
{
    poll_battery();
    poll_net();
}

static char *text(const char *name)
{
    char buf[256];
    size_t n = sizeof buf;
    return sysctlbyname(name, buf, &n, NULL, 0) == 0 ? g_strndup(buf, n) : NULL;
}

char *mac_version(void)
{
    char *v = text("kern.osproductversion"), *s = v ? g_strdup_printf("macOS %s", v) : NULL;
    g_free(v);
    return s;
}

char *mac_model(void) { return text("hw.model"); }
char *mac_processor(void) { return text("machdep.cpu.brand_string"); }

bool mac_memory(guint64 *free_, guint64 *total)
{
    size_t n = sizeof *total;
    vm_statistics64_data_t vm;
    mach_msg_type_number_t count = HOST_VM_INFO64_COUNT;
    if (sysctlbyname("hw.memsize", total, &n, NULL, 0) != 0 ||
        host_statistics64(mach_host_self(), HOST_VM_INFO64, (host_info64_t)&vm, &count) != KERN_SUCCESS)
        return false;
    *free_ = ((guint64)vm.free_count + vm.inactive_count) * vm_kernel_page_size;
    return true;
}

long mac_uptime(void)
{
    struct timeval boot;
    size_t n = sizeof boot;
    return sysctlbyname("kern.boottime", &boot, &n, NULL, 0) == 0 ? (long)(time(NULL) - boot.tv_sec) : -1;
}
