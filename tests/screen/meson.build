# Screen tests: the widgets and the windows of bluerig drawn on the virtual screen of S-Lang, on
# a pseudo-terminal of the test, and driven by the keys of the user (tests/screen/screen.h)
if get_option('screen') != 'slang' or not have_terminal
  subdir_done()
endif

# a test of the screen waits for processes and redraws: the 4 seconds check gives one are not
# enough on a slow machine
screen_env = ['CK_DEFAULT_TIMEOUT=30']

screen_c_args = test_c_args + [
  '-DTEST_SKIN_DIR="@0@"'.format(meson.project_source_root() / 'misc' / 'skins'),
]

screen_editor_c_args = screen_c_args + [
  '-DTEST_SHARE_DIR="@0@"'.format(meson.project_source_root() / 'tests' / 'src' / 'fixtures'),
  '-DTEST_MISC_DIR="@0@"'.format(meson.project_source_root() / 'misc'),
]

foreach name : ['screen_dialog', 'screen_widgets', 'screen_textarea', 'screen_table', 'screen_menu', 'screen_listbox', 'screen_complete', 'codepage_window', 'runtime_screen', 'syntax_colors']
  test(name,
    executable(name, name + '.c',
      c_args: screen_c_args,
      dependencies: [test_src_deps, terminal_dep]),
    workdir: meson.current_build_dir(),
    suite: 'screen',
    env: screen_env)
endforeach

# the window Git on the screen of the editor, in a work tree of the test; the diffviewer, a module
# in bluerig, built in
test('git_window',
  executable('git_window', 'git_window.c',
    '../../src/plugins/diffviewer/diffviewer.c',
    '../../src/plugins/diffviewer/align3.c',
    '../../src/plugins/diffviewer/compare.c',
    '../../src/plugins/diffviewer/search.c',
    '../../src/plugins/diffviewer/syntax.c',
    '../../src/plugins/diffviewer/text-lines.c',
    '../../src/plugins/diffviewer/ydiff.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep, xdiff_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the window of a request of the REST client; the plugin, a module in bluerig, built in
test('rest_window',
  executable('rest_window', 'rest_window.c',
    '../../src/plugins/rest/rest-plugin.c',
    '../../src/plugins/rest/rest-window.c',
    '../../src/plugins/rest/rest-pairs.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the tree of a project, bluerig -D
test('project_window',
  executable('project_window', 'project_window.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the build of a project, bluerig -D; the viewer, a module in bluerig, built in: the list of the
# build is a window of it
test('build_window',
  executable('build_window', 'build_window.c',
    '../../src/plugins/viewer/textwindow.c',
    '../../src/plugins/viewer/viewer.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the terminal of the editor, the shell on a pty of its own in a window; the terminal, a module in
# bluerig, built in
test('terminal_window',
  executable('terminal_window', 'terminal_window.c',
    '../../src/plugins/terminal/terminal.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, libmcterm_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the terminal closer: marks, the cursor, the mouse, the shell line, the search, a resize
test('mcterm_window',
  executable('mcterm_window', 'mcterm_window.c',
    '../../src/plugins/terminal/terminal.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, libmcterm_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 90)

# the viewer on the screen of the editor: its service, the preview, a window of text
test('viewer_window',
  executable('viewer_window', 'viewer_window.c',
    '../../src/plugins/viewer/textwindow.c',
    '../../src/plugins/viewer/viewer.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the coverage of a project, bluerig -D
test('coverage_window',
  executable('coverage_window', 'coverage_window.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the spelling of a text, by aspell or hunspell where there is one
test('spell_window',
  executable('spell_window', 'spell_window.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the ctags of a project, bluerig -D, where there is a ctags to index it
test('ctags_window',
  executable('ctags_window', 'ctags_window.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the help, the man page and the screens of the help made into one file as bluerig installs it
test('help_window',
  executable('help_window', 'help_window.c',
    c_args: [screen_editor_c_args,
      '-DTEST_SOURCE_DIR="@0@"'.format(meson.project_source_root())],
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the dialogs of the menu Options: the keys, the plugins, the look
test('options_window',
  executable('options_window', 'options_window.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the history of the files the editor opened
test('history_window',
  executable('history_window', 'history_window.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the user menu of the editor: the commands of the user run in the shell
test('usermenu_window',
  executable('usermenu_window', 'usermenu_window.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the dialog that picks a file or a directory
test('filechooser_window',
  executable('filechooser_window', 'filechooser_window.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# Lua in the editor: the scripts run through the host, and listed in Manage plugins
if lua.found()
  test('lua_window',
    executable('lua_window', 'lua_window.c',
      c_args: [screen_editor_c_args,
        '-DTEST_LUA_RUNTIME_DIR="@0@"'.format(meson.project_build_root() / 'src' / 'plugins' / 'lua'),
        '-DTEST_LUA_SCRIPTS_DIR="@0@"'.format(
          meson.project_source_root() / 'src' / 'plugins' / 'lua' / 'scripts'),
        '-DTEST_LUA_MODULES_DIR="@0@"'.format(
          meson.project_source_root() / 'src' / 'plugins' / 'lua' / 'lib'),
        '-DTEST_LUA_FIXTURES_DIR="@0@"'.format(meson.current_source_dir() / 'lua'),
      ],
      dependencies: [test_src_deps, terminal_dep]),
    workdir: meson.current_build_dir(),
    suite: 'screen',
  env: screen_env,
    timeout: 60)

  # the REST client: its script over its windows, the plugin built in, and a service of the test
  test('rest_client',
    executable('rest_client', 'rest_client.c',
      '../../src/plugins/rest/rest-plugin.c',
      '../../src/plugins/rest/rest-window.c',
      '../../src/plugins/rest/rest-pairs.c',
      c_args: [screen_editor_c_args,
        '-DTEST_LUA_RUNTIME_DIR="@0@"'.format(meson.project_build_root() / 'src' / 'plugins' / 'lua'),
        '-DTEST_LUA_SCRIPTS_DIR="@0@"'.format(
          meson.project_source_root() / 'src' / 'plugins' / 'lua' / 'scripts'),
        '-DTEST_LUA_MODULES_DIR="@0@"'.format(
          meson.project_source_root() / 'src' / 'plugins' / 'lua' / 'lib'),
      ],
      dependencies: [test_src_deps, terminal_dep]),
    workdir: meson.current_build_dir(),
    suite: 'screen',
    env: screen_env,
    timeout: 60)
endif

# the commands of the file of the editor: save, save as, sudo, blocks, goto, quit, undo history
test('editcmd_window',
  executable('editcmd_window', 'editcmd_window.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the commands of the editor on a text, a table of them
test('edit_commands',
  executable('edit_commands', 'edit_commands.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the mouse in the editor and the commands of its screen
test('editor_mouse',
  executable('editor_mouse', 'editor_mouse.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the dialogs of the editor: macros, repeat, options, syntax, search and replace, layouts
test('editor_dialogs',
  executable('editor_dialogs', 'editor_dialogs.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)

# the text of the editor drawn: visible tabs, the margin, blocks, codes, notes, folds
test('editor_draw',
  executable('editor_draw', 'editor_draw.c',
    c_args: screen_editor_c_args,
    dependencies: [test_src_deps, terminal_dep]),
  workdir: meson.current_build_dir(),
  suite: 'screen',
  env: screen_env,
  timeout: 60)
