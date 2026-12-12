lib_tests = {
  'key': 'key.c',
  'library_independ': 'library_independ.c',
  'canonicalize_pathname': 'canonicalize_pathname.c',
  'mc_build_filename': 'mc_build_filename.c',
  'mc_realpath': 'mc_realpath.c',
  'mctree_model': 'mctree_model.c',
  'mctree_view': 'mctree_view.c',
  'name_quote': 'name_quote.c',
  'serialize': 'serialize.c',
  'tempdir': 'tempdir.c',
  'plugin_service': 'plugin_service.c',
  'runtime_events': 'runtime_events.c',
  'terminal': 'terminal.c',
  'tty': 'tty.c',
  'tty_color': 'tty_color.c',
  'utilunix__mc_pread_signal': 'utilunix__mc_pread_signal.c',
  'utilunix__mc_pstream_get_string': 'utilunix__mc_pstream_get_string.c',
  'utilunix__my_system_fork_fail': 'utilunix__my_system-fork_fail.c',
  'utilunix__my_system_fork_child_shell': 'utilunix__my_system-fork_child_shell.c',
  'utilunix__my_system_fork_child': 'utilunix__my_system-fork_child.c',
  'lib_small': 'lib_small.c',
  'util_misc': 'util_misc.c',
  'shell': 'shell.c',
  'x_basename': 'x_basename.c',
}

foreach name, source : lib_tests
  test(name,
    executable(name, source, c_args: test_c_args, dependencies: test_lib_deps),
    workdir: meson.current_build_dir(),
    suite: 'lib')
endforeach

# colors come on without a terminal only with S-Lang: ncurses has none before initscr(), and
# no characters of its line drawing either
if get_option('screen') == 'slang'
  test('skin_colors',
    executable('skin_colors', 'skin_colors.c', c_args: test_c_args, dependencies: test_lib_deps),
    workdir: meson.current_build_dir(),
    suite: 'lib')
  # lib/tty on a pseudo-terminal: what it asks of the terminal and writes to it
  if have_terminal
    test('tty_terminal',
      executable('tty_terminal', 'tty_terminal.c', c_args: test_c_args,
        dependencies: [test_lib_deps, terminal_dep]),
      workdir: meson.current_build_dir(),
      suite: 'lib',
      timeout: 60)
  endif
  test('skin_lines',
    executable('skin_lines', 'skin_lines.c', c_args: test_c_args, dependencies: test_lib_deps),
    workdir: meson.current_build_dir(),
    suite: 'lib')
endif

if have_gmodule
  # a runtime plugin for the loader to find: the only module in this directory
  fixture = shared_module('runtime-plugin-fixture',
    'runtime_plugin_fixture.c',
    name_prefix: '',
    dependencies: glib)

  test('extension_runtime',
    executable('extension_runtime', 'extension_runtime.c',
      c_args: test_c_args + [
        '-DTEST_RUNTIME_PLUGIN_DIR="@0@"'.format(meson.current_build_dir()),
        # the suffix of a module is .so or .dylib, depending on the platform
        '-DTEST_RUNTIME_PLUGIN_FIXTURE="@0@"'.format(fixture.full_path()),
      ],
      dependencies: test_lib_deps),
    depends: fixture,
    workdir: meson.current_build_dir(),
    suite: 'lib')

  if lua.found()
    test('lua_runtime',
      executable('lua_runtime', 'lua_runtime.c',
        c_args: test_c_args + [
          '-DTEST_LUA_RUNTIME_DIR="@0@"'.format(meson.project_build_root() / 'src' / 'plugins' / 'lua'),
          '-DTEST_LUA_SCRIPTS_DIR="@0@"'.format(
            meson.project_source_root() / 'src' / 'plugins' / 'lua' / 'scripts'),
          '-DTEST_LUA_MODULES_DIR="@0@"'.format(
            meson.project_source_root() / 'src' / 'plugins' / 'lua' / 'lib'),
          '-DTEST_LUA_EXAMPLES_DIR="@0@"'.format(
            meson.project_source_root() / 'src' / 'plugins' / 'lua' / 'examples'),
          '-DTEST_LUA_CHECKS_DIR="@0@"'.format(meson.current_source_dir() / 'lua-checks'),
        ],
        dependencies: test_lib_deps),
      depends: mc_lua,
      workdir: meson.current_build_dir(),
      suite: 'lib')
  endif

  subdir('editor_plugin')
endif

subdir('mcconfig')
subdir('search')
subdir('strutil')
subdir('widget')
