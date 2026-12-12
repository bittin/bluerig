/*
   Lua in the editor on the screen: the scripts bluerig ships and scripts of the test run by their
   keys through the host, their dialogs answered, what they do to the text read back; the
   scripts listed in Manage plugins

   Copyright (C) 2026
   Ilia Maslakov <il.smind@gmail.com>

   This file is part of bluerig.

   bluerig is free software: you can redistribute it
   and/or modify it under the terms of the GNU General Public License as
   published by the Free Software Foundation, either version 3 of the License,
   or (at your option) any later version.

   bluerig is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
   GNU General Public License for more details.

   You should have received a copy of the GNU General Public License
   along with this program.  If not, see <https://www.gnu.org/licenses/>.
 */

#define TEST_SUITE_NAME "/screen/lua"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

#include "lib/extension-runtime.h"

#include "src/editor/editwidget.h"  // struct WEdit
#include "src/events_init.h"
#include "src/keymap.h"
#include "src/runtime-host.h"

/* --------------------------------------------------------------------------------------------- */

/* the text of the window of the editor */
static char *
text_of_editor (void)
{
    WEdit *e = edit_find_editor (dlg);
    GString *s = g_string_new ("");
    off_t i;

    for (i = 0; i < e->buffer.size; i++)
        g_string_append_c (s, (char) edit_buffer_get_byte (&e->buffer, i));
    return g_string_free (s, FALSE);
}

/* --------------------------------------------------------------------------------------------- */

/* @from copied to @to, written by its owner alone, as Lua takes a directory of scripts */
static void
copy_secure (const char *from, const char *to)
{
    const char *cp[] = { "cp", "-r", from, to, NULL };
    const char *chmod[] = { "chmod", "-R", "go-w", to, NULL };
    int status = -1;

    ck_assert (g_spawn_sync (NULL, (char **) cp, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                             &status, NULL));
    ck_assert_int_eq (status, 0);
    ck_assert (g_spawn_sync (NULL, (char **) chmod, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL,
                             NULL, &status, NULL));
    ck_assert_int_eq (status, 0);
}

/* --------------------------------------------------------------------------------------------- */

/* the packages of the test in the scripts of the user */
static void
packages (void)
{
    char *dir = g_build_filename (home, ".local", "share", "bluerig", "lua", (char *) NULL);
    char *scripts = g_build_filename (dir, "scripts", (char *) NULL);

    ck_assert (g_mkdir_with_parents (dir, 0700) == 0);
    copy_secure (TEST_LUA_FIXTURES_DIR, scripts);
    g_free (scripts);
    g_free (dir);
}

/* --------------------------------------------------------------------------------------------- */

/* the log of the scripts, or "" */
static char *
log_text (void)
{
    char *text = NULL;

    if (!g_file_get_contents (g_getenv ("BLUERIG_LOG_FILE"), &text, NULL, NULL))
        text = g_strdup ("");
    return text;
}

/* --------------------------------------------------------------------------------------------- */

#define ck_text(expected)                                                                          \
    do                                                                                             \
    {                                                                                              \
        char *t_ = text_of_editor ();                                                              \
                                                                                                   \
        ck_assert_str_eq (t_, (expected));                                                         \
        g_free (t_);                                                                               \
    }                                                                                              \
    while (0)

#define ck_log_has(part)                                                                           \
    do                                                                                             \
    {                                                                                              \
        char *l_ = log_text ();                                                                    \
                                                                                                   \
        ck_assert_msg (strstr (l_, (part)) != NULL, "not in the log: %s\n%s", (part), l_);         \
        g_free (l_);                                                                               \
    }                                                                                              \
    while (0)

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    GError *error = NULL;

    editor_setup ("text");
    {
        // a copy of the scripts bluerig ships: Lua takes no directory others may write to, and a
        // tree checked out in a container may be one
        char *copy = g_build_filename (home, "shipped", (char *) NULL);
        char *modules = g_build_filename (home, "modules", (char *) NULL);

        copy_secure (TEST_LUA_SCRIPTS_DIR, copy);
        g_setenv ("MC_LUA_TEST_SYSTEM_SCRIPTS_DIR", copy, TRUE);
        copy_secure (TEST_LUA_MODULES_DIR, modules);
        g_setenv ("MC_LUA_TEST_SYSTEM_MODULES_DIR", modules, TRUE);
        g_free (modules);
        g_free (copy);
    }
    packages ();
    {
        char *log = g_build_filename (home, "log", (char *) NULL);

        g_setenv ("BLUERIG_LOG_FILE", log, TRUE);
        g_free (log);
    }
    runtime_host_services_init ();
    mc_runtime_plugins_set_directory_for_tests (TEST_LUA_RUNTIME_DIR);
    ck_assert_msg (mc_runtime_plugins_load (&error), "%s", error != NULL ? error->message : "");
    editor_start ();
    // what main () does once the scripts are loaded: from now on an error shows
    events_publish_runtime_startup ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
    mc_runtime_plugins_shutdown ();
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

#define T_TAB "\t"
#define T_F4  "\033OS"

/* the editor as a script sees it: what it says of the text and the cursor, and the text it
   changes by a range, by an edit of several changes and by the cursor */
START_TEST (test_editor)
{
    type ("hello-lua\nalpha beta\ngamma\n");
    key (ALT ('1'));
    ck_text ("ALPHA-BETAaGpha beta\n"
             "[lines=4 bytes=27 ro=false mod=true;path=;tab=8;ro=false;ovr=false;ovr2=true;"
             "cur=4:1;text=hello;all=27;get=hello;sel=none;seltext=nil;cur2=2:1]gamma\n");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the selection: its kind and its text, replaced */
START_TEST (test_selection)
{
    type ("one two three");
    key (KEY_HOME);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_F (3));
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_RIGHT);
    key (KEY_F (3));
    key (ALT ('7'));
    ck_text ("one [linear:two] three");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a dialog of every control: its values given back with the button pressed; another button;
   cancelled */
START_TEST (test_dialog)
{
    answer ("Probe dialog", "new" T_ENTER);
    key (ALT ('2'));
    answer ("Probe dialog", "\033h");
    key (ALT ('2'));
    answer ("Probe dialog", T_TAB " " T_TAB T_TAB "\033c");
    key (ALT ('2'));
    ck_assert (answered ());
    ck_text ("[button=ok;name=new;flag=false;pick=b][button=other;name=old;flag=false;pick=b]"
             "[dialog=cancelled]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a shell command: its output, its errors and its code; output cut short; a signal; nothing to
   run */
START_TEST (test_process)
{
    key (ALT ('3'));
    ck_text ("[out=out err=err code=3;trunc=0123 true;signal=9;empty=nil invalid_command]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the status line, a message, the log at every level, the width of text and the colors of the
   terminal */
START_TEST (test_ui)
{
    answer ("Probe message", T_ENTER);
    key (ALT ('4'));
    ck_assert (answered ());
    ck_shown ("probe status");
    ck_text ("[width=3;colors=16;core=16;scan=nil not_supported]");
    ck_log_has ("lua/probe debug: d\n");
    ck_log_has ("lua/probe info: i\n");
    ck_log_has ("lua/probe warn: w\n");
    ck_log_has ("lua/probe error: e\n");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a script that fails: its traceback in the log, a word of it on the status line */
START_TEST (test_error)
{
    key (ALT ('5'));
    key (ALT ('5'));
    ck_log_has ("lua/probe/macro error: ");
    ck_log_has ("probe failed on purpose");
    ck_shown ("lua/probe:");
    ck_text ("");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a screen of a script: Enter on its table, its action, F10 closes it */
START_TEST (test_screen)
{
    answer ("probe ready",
            T_DOWN T_ENTER "\033OQ"
                           "\033[21~");
    key (ALT ('8'));
    ck_assert (answered ());
    ck_text ("[enter=1;action=mark;closed=true]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the scripts bluerig ships: the output of a command, a literal, the lines sorted */
START_TEST (test_shipped)
{
    answer ("Insert command output", "echo hello-lua" T_ENTER);
    key (ALT ('u'));
    answer ("Insert literal", "U+0041" T_ENTER);
    key (XCTRL ('q'));
    ck_assert (answered ());
    ck_text ("hello-lua\nA");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the keys of the scripts bluerig ships are those of the keymap: the menu shows them, the user
   gives Ctrl-Q to another action and F12 to the script; Ctrl-D is Delete */
START_TEST (test_shipped_keys)
{
    char *path = g_build_filename (home, ".config", "bluerig", "keymap.ini", (char *) NULL);
    int i;

    key (KEY_F (9));
    key (KEY_DOWN);
    for (i = 0; i < 12 && !shown ("Insert literal..."); i++)
        key (KEY_RIGHT);
    ck_shown ("Insert literal...");
    ck_assert (shown ("Ctrl-q") || shown ("Ctrl-Q"));
    key (KEY_F (10));

    type ("abc");
    key (KEY_HOME);
    key (XCTRL ('d'));
    ck_text ("bc");

    ck_assert (g_file_set_contents (
        path, "[editor]\nInsertLiteral=f12\nSaveAs=\nDeleteLine=ctrl-q\n", -1, NULL));
    g_free (path);
    keymap_save_old_maps ();
    keymap_free ();
    keymap_load (TRUE);
    keymap_refresh_widgets ();

    key (XCTRL ('q'));
    ck_text ("");
    answer ("Insert literal", "U+0041" T_ENTER);
    key (KEY_F (12));
    ck_assert (answered ());
    ck_text ("A");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F11 is the user menu, no script takes it; Base64 is in the menu Format */
START_TEST (test_shipped_f11)
{
    char *path = g_build_filename (home, ".config", "bluerig", "menu", (char *) NULL);
    int i;

    ck_assert (g_file_set_contents (path, "a   A line of the menu\n    true\n", -1, NULL));
    g_free (path);
    answer ("A line of the menu", T_F10);
    key (KEY_F (11));
    ck_assert (answered ());

    key (KEY_F (9));
    key (KEY_DOWN);
    for (i = 0; i < 12 && !shown ("Base64..."); i++)
        key (KEY_RIGHT);
    ck_shown ("Base64...");
    answer ("Select Base64 text first.", T_ENTER);
    for (i = 0; i < 5; i++)
        key (KEY_DOWN);
    key ('\n');
    ck_assert (answered ());
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the lines selected, sorted */
START_TEST (test_sort)
{
    type ("pear\napple\nfig\n");
    key (KEY_HOME);
    key (KEY_UP);
    key (KEY_UP);
    key (KEY_UP);
    key (KEY_F (3));
    key (KEY_DOWN);
    key (KEY_DOWN);
    key (KEY_DOWN);
    key (KEY_F (3));
    answer ("Sort selection", T_ENTER);
    key (ALT ('t'));
    ck_assert (answered ());
    ck_text ("apple\nfig\npear\n");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* --------------------------------------------------------------------------------------------- */

#define T_DOWNS(n) T_DOWN_##n
#define T_DOWN_5   T_DOWN T_DOWN T_DOWN T_DOWN T_DOWN
#define T_DOWN_6   T_DOWN_5 T_DOWN
#define T_DOWN_7   T_DOWN_6 T_DOWN
#define T_DOWN_8   T_DOWN_7 T_DOWN
/* the buttons of the list of the scripts */
#define T_SETTINGS "\033s"
#define T_CLOSE    "\033c"

/* the file @rel of the settings of the user, or NULL */
static char *
config_file (const char *rel)
{
    char *path = g_build_filename (home, ".config", "bluerig", rel, (char *) NULL);
    char *text = NULL;

    (void) g_file_get_contents (path, &text, NULL, NULL);
    g_free (path);
    return text;
}

/* --------------------------------------------------------------------------------------------- */

/* Manage plugins, F4 on the Lua engine: the list of the scripts; the answers asked for before
   given */
static void
scripts_list (void)
{
    key (KEY_F (9));
    type ("o");
    type ("p");
    ck_assert (answered ());
}

/* --------------------------------------------------------------------------------------------- */

/* the settings of a script that has a dialog of its own */
START_TEST (test_scripts_settings)
{
    answer ("Manage Plugins", T_F4);
    answer ("Lua scripts", T_DOWNS (8) T_SETTINGS);
    answer ("The settings of the probe", T_ENTER);
    answer ("Lua scripts", T_CLOSE);
    answer ("Manage Plugins", T_CLOSE);
    scripts_list ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a script with no settings and many actions: the one chosen runs */
START_TEST (test_scripts_actions)
{
    answer ("Manage Plugins", T_F4);
    answer ("Lua scripts", T_DOWNS (6) T_SETTINGS);
    answer ("Run Lua action", T_DOWN T_DOWN T_ENTER);
    answer ("Lua scripts", T_CLOSE);
    answer ("Manage Plugins", T_CLOSE);
    scripts_list ();
    ck_text ("[out=out err=err code=3;trunc=0123 true;signal=9;empty=nil invalid_command]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a script with one action runs it at once; a script with none says so */
START_TEST (test_scripts_one_or_none)
{
    answer ("Manage Plugins", T_F4);
    answer ("Lua scripts", T_DOWNS (5) T_SETTINGS);
    // "Insert literal" is in the list too: the title of the dialog
    answer ("- Insert literal -", "U+0042" T_ENTER);
    // the byte inserted, on the status line of the editor; Settings has the focus: Tab, Tab to
    // the list
    answer ("/   1b)", T_TAB T_TAB T_DOWN T_DOWN T_SETTINGS);
    answer ("The selected script has no runnable actions.", T_ENTER);
    answer ("Lua scripts", T_CLOSE);
    answer ("Manage Plugins", T_CLOSE);
    scripts_list ();
    ck_text ("B");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Space turns a script off, plugins.ini keeps it; Space on the engine turns Lua off */
START_TEST (test_scripts_off)
{
    char *text;

    answer ("Manage Plugins", T_F4);
    answer ("Lua scripts", T_DOWNS (7) " " T_CLOSE);
    answer ("Manage Plugins", " " T_CLOSE);
    scripts_list ();
    text = config_file ("plugins.ini");
    ck_assert_ptr_nonnull (text);
    ck_assert_msg (strstr (text, "probe-quiet") != NULL, "%s", text);
    g_free (text);
    text = config_file ("ini");
    ck_assert_ptr_nonnull (text);
    ck_assert_msg (strstr (text, "[Lua]") != NULL && strstr (text, "enabled=false") != NULL, "%s",
                   text);
    g_free (text);
}
END_TEST

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_set_timeout (tc_core, 60);
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_editor);
    tcase_add_test (tc_core, test_scripts_settings);
    tcase_add_test (tc_core, test_scripts_actions);
    tcase_add_test (tc_core, test_scripts_one_or_none);
    tcase_add_test (tc_core, test_scripts_off);
    tcase_add_test (tc_core, test_selection);
    tcase_add_test (tc_core, test_dialog);
    tcase_add_test (tc_core, test_process);
    tcase_add_test (tc_core, test_ui);
    tcase_add_test (tc_core, test_error);
    tcase_add_test (tc_core, test_screen);
    tcase_add_test (tc_core, test_shipped);
    tcase_add_test (tc_core, test_shipped_keys);
    tcase_add_test (tc_core, test_shipped_f11);
    tcase_add_test (tc_core, test_sort);

    return mctest_run_all (tc_core);
}
