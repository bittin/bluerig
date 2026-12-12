# The REST client: its windows, a module the editor loads at run time from plugins_dir.  What a
# request is and how it goes is the script rest's, over the http plugin.
rest_module = shared_module('rest',
  'rest-plugin.c', 'rest-window.c', 'rest-pairs.c',
  name_prefix: '',
  c_args: src_c_args,
  dependencies: [glib_dep, intl, screen_headers],
  install: true,
  install_dir: plugins_dir,
)
plugin_build_dirs += meson.current_build_dir()
