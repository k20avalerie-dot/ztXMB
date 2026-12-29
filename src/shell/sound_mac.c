#include "sound_mac.h"
#include <AudioToolbox/AudioToolbox.h>
#include <CoreAudio/CoreAudio.h>
#include <math.h>
#include <stdlib.h>

#define OUT kAudioObjectPropertyScopeOutput

static AudioObjectPropertyAddress at(AudioObjectPropertySelector what, AudioObjectPropertyScope scope)
{
    return (AudioObjectPropertyAddress){what, scope, kAudioObjectPropertyElementMain};
}

static bool get(AudioObjectID o, AudioObjectPropertySelector what, AudioObjectPropertyScope scope,
                void *value, UInt32 size)
{
    AudioObjectPropertyAddress a = at(what, scope);
    return AudioObjectHasProperty(o, &a) && !AudioObjectGetPropertyData(o, &a, 0, NULL, &size, value);
}

static void set(AudioObjectID o, AudioObjectPropertySelector what, AudioObjectPropertyScope scope,
                const void *value, UInt32 size)
{
    AudioObjectPropertyAddress a = at(what, scope);
    if (AudioObjectHasProperty(o, &a))
        AudioObjectSetPropertyData(o, &a, 0, NULL, size, value);
}

static AudioObjectID device(void)
{
    AudioObjectID d = kAudioObjectUnknown;
    get(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal,
        &d, sizeof d);
    return d;
}

bool sound_mac_get(int *percent, bool *muted)
{
    AudioObjectID d = device();
    Float32 v;
    UInt32 m = 0;
    if (d == kAudioObjectUnknown || !get(d, kAudioHardwareServiceDeviceProperty_VirtualMainVolume, OUT, &v, sizeof v))
        return false;
    get(d, kAudioDevicePropertyMute, OUT, &m, sizeof m);
    *percent = (int)lroundf(v * 100);
    *muted = m != 0;
    return true;
}

void sound_mac_set(int percent)
{
    Float32 v = percent / 100.0f;
    set(device(), kAudioHardwareServiceDeviceProperty_VirtualMainVolume, OUT, &v, sizeof v);
}

void sound_mac_mute(bool on)
{
    UInt32 m = on;
    set(device(), kAudioDevicePropertyMute, OUT, &m, sizeof m);
}

void sound_mac_outputs(void (*each)(int, const char *, bool))
{
    AudioObjectPropertyAddress a = at(kAudioHardwarePropertyDevices, kAudioObjectPropertyScopeGlobal);
    UInt32 size = 0;
    if (AudioObjectGetPropertyDataSize(kAudioObjectSystemObject, &a, 0, NULL, &size) || !size)
        return;
    AudioObjectID *ids = calloc(1, size), now = device();
    if (ids && !AudioObjectGetPropertyData(kAudioObjectSystemObject, &a, 0, NULL, &size, ids))
        for (UInt32 i = 0; i < size / sizeof *ids; i++) {
            UInt32 can = 0, hidden = 0;
            CFStringRef name = NULL;
            char text[256];
            get(ids[i], kAudioDevicePropertyDeviceCanBeDefaultDevice, OUT, &can, sizeof can);
            get(ids[i], kAudioDevicePropertyIsHidden, OUT, &hidden, sizeof hidden);
            if (!can || hidden || !get(ids[i], kAudioObjectPropertyName, kAudioObjectPropertyScopeGlobal, &name, sizeof name))
                continue;
            if (CFStringGetCString(name, text, sizeof text, kCFStringEncodingUTF8))
                each((int)ids[i], text, ids[i] == now);
            CFRelease(name);
        }
    free(ids);
}

void sound_mac_choose(int id)
{
    AudioObjectID d = (AudioObjectID)id;
    set(kAudioObjectSystemObject, kAudioHardwarePropertyDefaultOutputDevice, kAudioObjectPropertyScopeGlobal,
        &d, sizeof d);
}
