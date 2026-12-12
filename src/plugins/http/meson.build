# The http plugin: a module the editor loads at run time from plugins_dir.  It offers the service
# "http" to the scripts; libcurl it loads itself the first time a request starts, so it builds
# without libcurl and the editor starts without it.
http_module = shared_module('http',
  'http-body.c',
  'http-curl.c',
  'http-file.c',
  'http-plugin.c',
  'http-redirect.c',
  'http-request.c',
  'http-worker.c',
  name_prefix: '',
  c_args: src_c_args,
  dependencies: [glib_dep, intl, screen_headers, dependency('threads')],
  install: true,
  install_dir: plugins_dir,
)
plugin_build_dirs += meson.current_build_dir()
