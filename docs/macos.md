# The menu on macOS

`meson.build` builds only `src/shell` there. The Linux build does not use any of
the files below.

| Linux | macOS |
|---|---|
| wl.c (Wayland, EGL) | sdl.c (SDL3): window, keyboard, mouse, frames |
| gamepad.c (evdev) | gamepad_sdl.c |
| audio.c, PipeWire part | audio.c, SDL part; the mixer is shared |
| gfx.c, EGL contexts | gfx_mac.c (CGL) |
| apps.c, .desktop files | apps_mac.m: applications, and the installed games of Steam |
| set_sound.c, wpctl | sound_mac.c (CoreAudio) |
| status.c, /proc and /sys | status_mac.c (IOKit, SystemConfiguration, sysctl) |
| EGL, GLES2 and GL headers, immintrin.h | mac/ (immintrin.h leads to sse2neon) |

## OpenGL 4.1
The wave's shaders ask for 4.3. `lowerToGl41()` in `wave-original/gui/small_gui.h`
takes `binding=` out of them, which `setBindings()` then sets through the API, and
adds `packHalf2x16()` and `unpackHalf2x16()`. Primitive restart uses the index
0xffff of OpenGL 3.1 instead of the fixed index of 4.3.

## Different from Linux
- It is a program among others: it cannot lie over a running game, which goes on
  behind it. Without the keyboard focus it ignores controllers, except for the PS (or
  Xbox) button: that brings the menu to the front, and goes back to the program.
- "Return" and "Quit Game" (`running_mac.m`) are there only for what the menu started. Steam
  and the emulators start programs of names unknown to us; the first new one counts. If it is
  still there 10 s after Quit Game, the menu offers to end it by force.
- Photos, music and videos open with the program set in the Finder
  (`photo_command`, `music_command` and `video_command` change that).
- Users has Standby Mode and Quit XMB. Network, Bluetooth, brightness and power
  settings are missing.
- The sound device is closed after 20 silent seconds, or the Mac would not sleep.
- Assets: `ZRN_XMB_ASSETS`, `~/.local/share/zrn-xmb/assets`, `Resources/assets` of
  an application bundle, then `assets-extracted/` of the source it was built from.

## Applications
`/Applications`, `~/Applications` and `/System/Applications` are searched three folders
deep. The category in the application's `Info.plist` decides about the column; `known[]`
in `apps_mac.m` has those that give none. The shortcuts that Steam makes in
`~/Applications` are left out when the game itself is in the list. All is read again when
the menu gets the keyboard back.

## Emulators
`games/zrn-games` runs with Apple's `/usr/bin/python3`, so it needs the command line
developer tools (`xcode-select --install`); without them the menu does not offer it.
It finds RPCS3, PCSX2, DuckStation and Dolphin by bundle identifier in `/Applications` and
`~/Applications`, and writes their first settings to `~/Library/Application Support`.
Everything else is as in games.md, but there is no Proton, no keyboard as a gamepad, no
Store, no watching for USB drives and no log screen. Test: `games/test/test_mac.py games/zrn-games`
(pretend emulators; no real one has been tried).

## XMB.app
`tools/mac-app` makes `build/XMB.app` with all libraries inside. It is signed for this Mac
only: on another one the user has to allow it in System Settings > Privacy & Security. Homebrew's
libraries decide which macOS it needs at least. The assets are Sony's and stay out unless
you say `--with-assets`; do not pass such an application on.
