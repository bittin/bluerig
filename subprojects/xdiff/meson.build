# The xdiff library of git, as it is (see README), for the diff viewer.
project('xdiff', 'c',
  version: '2.56.0',
  license: 'LGPL-2.1-or-later AND BSD-3-Clause AND GPL-3.0-or-later',
  meson_version: '>= 0.61',
  default_options: ['c_std=gnu11'],
)

xdiff_lib = static_library('xdiff',
  'xdiffi.c',
  'xemit.c',
  'xhistogram.c',
  'xmerge.c',
  'xpatience.c',
  'xprepare.c',
  'xutils.c',
  dependencies: dependency('glib-2.0'),
  pic: true,
)

xdiff_dep = declare_dependency(
  link_with: xdiff_lib,
  include_directories: include_directories('.'),
)
