project('zrn-xmb', 'c', version: '0.1.0',
  default_options: ['c_std=gnu11', 'warning_level=2', 'buildtype=release'])
fs = import('fs')
if host_machine.system() == 'darwin' # only the menu, as a program with a window
  subdir('src/shell')
  subdir_done()
endif
if fs.exists('src/comp/meson.build')
  subdir('src/comp')
endif
if fs.exists('src/shell/meson.build')
  subdir('src/shell')
endif
if fs.exists('src/padmap/meson.build')
  subdir('src/padmap')
endif
if fs.exists('src/logscreen/meson.build')
  subdir('src/logscreen')
endif
