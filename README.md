# ztXMB

The PS3's XMB as a Linux desktop session: the menu, wave, sounds and start-up,
on its own Wayland compositor (wlroots, C). Runs on Arch Linux.

- PS3, PS2, PS1, GameCube and Wii games (RPCS3, PCSX2, DuckStation, Dolphin)
- Windows games through Proton, without Steam, and Linux games
- Finds games on USB drives, settings for each game, a Store with your own sources
- Wi-Fi, Bluetooth, sound, brightness and controllers from the Settings column
- Keyboard as a controller, for racing games

## Install
On Arch, Ubuntu 24.04, Debian 13, Fedora 43 and newer:

    curl -fsSL https://raw.githubusercontent.com/z3r0n3br4instorm/ztXMB/main/install.sh | bash

It builds ztXMB and adds "XMB" to the login screen, next to the desktop you have.
`--no-games` leaves out Proton and the emulators, `--uninstall` removes it:

    curl -fsSL https://raw.githubusercontent.com/z3r0n3br4instorm/ztXMB/main/install.sh | bash -s -- --uninstall

Or start the ISO from the releases on a USB drive, to try it or to install it as
the whole system.

## Build
    meson setup build && meson compile -C build

or as an Arch package with `install/PKGBUILD`. The ISO is made by `iso/build.sh`.

### macOS (Apple silicon)
Only the menu, as a program of its own: wave, sounds, start-up, keyboard, mouse,
controllers, photos, music, videos and files. It starts the Mac's applications, the
games of Steam, and discs in RPCS3, PCSX2, DuckStation and Dolphin. No Store or compositor.

    brew install meson ninja pkgconf qtbase sdl3 sse2neon pango librsvg jpeg-turbo
    meson setup build && meson compile -C build
    build/src/shell/zrn-xmb-shell

`tools/mac-app` makes `build/XMB.app`, which needs no Homebrew.
`--windowed` starts it in a window, Cmd+F switches, Cmd+Q quits. See `docs/macos.md`.

## Folders
| | |
|---|---|
| `src/` | compositor, menu, log screen |
| `games/`, `power/`, `install/` | game tools, charger guard, packaging |
| `iso/` | the live and install image |
| `assets-extracted/` | icons, sounds, fonts and wave of firmware 4.92 |
| `docs/` | how it works |

## Licence
GPL-2.0-or-later. The wave is based on
[ps3-xmb](https://github.com/Steinkoloss/ps3-xmb). The files in
`assets-extracted/` belong to Sony Interactive Entertainment.
