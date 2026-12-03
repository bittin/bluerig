# The modules of editor plugins the loader finds in this directory, one for every way a module
# can be; nothing else here is a module
editor_plugin_fixtures = {
  'good': ['-DFIXTURE_NAME="fixture-good"'],
  'disabled': ['-DFIXTURE_NAME="fixture-disabled"'],
  'null': ['-DFIXTURE_NAME="fixture-null"', '-DFIXTURE_NULL'],
  'version': ['-DFIXTURE_NAME="fixture-version"', '-DFIXTURE_VERSION=1'],
  'no-close': ['-DFIXTURE_NAME="fixture-no-close"', '-DFIXTURE_NO_CLOSE'],
  'no-entry': ['-DFIXTURE_NAME="fixture-no-entry"', '-DFIXTURE_NO_ENTRY'],
}

editor_plugin_modules = []
foreach name, args : editor_plugin_fixtures
  editor_plugin_modules += shared_module('fixture-' + name, 'fixture.c',
    name_prefix: '',
    c_args: args,
    include_directories: top_inc,
    dependencies: glib)
endforeach

test('editor_plugin',
  executable('editor_plugin', '../editor_plugin.c',
    c_args: test_c_args + [
      '-DTEST_EDITOR_PLUGIN_DIR="@0@"'.format(meson.current_build_dir()),
      '-DTEST_EDITOR_PLUGIN_GOOD="@0@"'.format(editor_plugin_modules[0].full_path()),
    ],
    dependencies: test_lib_deps),
  depends: editor_plugin_modules,
  workdir: meson.current_build_dir(),
  suite: 'lib')
