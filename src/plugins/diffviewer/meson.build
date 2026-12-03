xdiff_dep = subproject('xdiff').get_variable('xdiff_dep')

diffviewer_module = shared_module('diffviewer',
  'diffviewer.c',
  'align3.c',
  'compare.c',
  'search.c',
  'syntax.c',
  'text-lines.c',
  'ydiff.c',
  name_prefix: '',
  c_args: src_c_args,
  dependencies: [glib_dep, intl, screen_headers, xdiff_dep],
  install: true,
  install_dir: plugins_dir,
)
plugin_build_dirs += meson.current_build_dir()
