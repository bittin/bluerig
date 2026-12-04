/*
   The terminal of the editor on the screen: the shell in a window, its output, the history, the
   filter, the selection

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

#define TEST_SUITE_NAME "/screen/terminal"

#include "tests/mctest.h"

#include "lib/shell.h"

#include "tests/screen/editor.h"

/* --------------------------------------------------------------------------------------------- */

/* the terminal, a module of its own in bluerig, built into the test */
const mc_editor_plugin_t *mc_editor_plugin_register (void);

/* the shell of the user, as bluerig finds it */
static mc_shell_t shell = { SHELL_NONE, NULL, NULL, NULL };

/* --------------------------------------------------------------------------------------------- */

/* The home of the test, a file in the directory of the work, the shell of the user */
static void
setup_shell (const char *name, shell_type_t type)
{
    editor_setup ("work");
    put ("a.txt", "alpha\n");
    g_free (shell.path);
    shell.path = g_find_program_in_path (name);
    shell.type = type;
    shell.name = name;
    mc_global.shell = &shell;
    // the prompt of the user, the one the integration wraps
    g_setenv ("PS1", "$ ", TRUE);
    ck_assert (g_chdir (top) == 0);
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

/* sh: the integration typed in */
static void
setup (void)
{
    setup_shell ("sh", SHELL_SH);
}

/* --------------------------------------------------------------------------------------------- */

/* bash: started with the startup file of the terminal */
static void
setup_bash (void)
{
    char *bashrc;

    setup_shell ("bash", SHELL_BASH);
    // the startup file of the user is read before the integration: the prompt is the one set there
    bashrc = g_build_filename (home, ".bashrc", (char *) NULL);
    ck_assert (g_file_set_contents (bashrc, "PS1='$ '\n", -1, NULL));
    g_free (bashrc);
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    mc_global.shell = NULL;
    editor_teardown ();
}

/* --------------------------------------------------------------------------------------------- */

/* the output of the probe, the prompt again under it */
static gboolean
ready_shown (void)
{
    int row;
    char *next;
    gboolean there;

    if (!screen_find ("|ready ", &row, NULL))
        return FALSE;
    next = screen_row (row + 1);
    there = strstr (next, "|$ ") != NULL;
    g_free (next);
    return there;
}

/* --------------------------------------------------------------------------------------------- */

/* Ctrl-O: the shell in a window under the files, at its prompt */
static void
open_shell (void)
{
    int i;

    key (XCTRL ('o'));
    ck_wait_for ("|$ ");
    /* the sh of busybox drops what is typed first after the startup line of the terminal: a
       line that says it was read whole, typed again until it is */
    for (i = 0; i < 5 && !ready_shown (); i++)
    {
        type ("\025echo re''ady\r");
        (void) pump (ready_shown, 2);
    }
    ck_assert (ready_shown ());
}

/* --------------------------------------------------------------------------------------------- */

/* the prompt again, under the last line of the output */
static gboolean
prompt_after_40 (void)
{
    int row;
    char *next;
    gboolean there;

    if (!screen_find ("|line-40 ", &row, NULL))
        return FALSE;
    next = screen_row (row + 1);
    there = strstr (next, "|$ ") != NULL;
    g_free (next);
    return there;
}

/* --------------------------------------------------------------------------------------------- */

/* line-1 to line-40, the window of the terminal is too low for them all */
static void
forty_lines (void)
{
    open_shell ();
    type ("for i in $(seq 40); do echo line-$i; done\r");
    if (!pump (prompt_after_40, 10))
        screen_dump ();
    ck_assert_msg (prompt_after_40 (), "no prompt after line-40");
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* A command typed into the shell and what it writes; the title, the directory of the shell */
START_TEST (test_open)
{
    open_shell ();
    if (SHELL_DIR_IN_TITLE)
        ck_shown ("[~/work]");
    // the quotes go: what is shown is what the command wrote, not what was typed
    type ("echo he''llo\r");
    ck_wait_for ("|hello ");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The shell goes into a directory: the title follows it */
START_TEST (test_cd)
{
    open_shell ();
    if (!SHELL_DIR_IN_TITLE)
        return;
    type ("mkdir sub && cd sub\r");
    ck_wait_for ("[~/work/sub]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* PgUp a page back in what the shell wrote, Ctrl-Home to the first row, Ctrl-End to the prompt */
START_TEST (test_history)
{
    forty_lines ();
    ck_assert (!shown ("|line-35 "));
    key (KEY_PPAGE);
    ck_shown ("|line-35 ");
    ck_assert (!shown ("|line-40 "));
    // the top: the line that found the shell ready
    key (KEY_HOME | KEY_M_CTRL);
    ck_shown ("|ready ");
    ck_assert (!shown ("|line-35 "));
    key (KEY_END | KEY_M_CTRL);
    ck_shown ("|line-40 ");
    ck_shown ("|$ ");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-S: a text looked for back in the output */
START_TEST (test_search)
{
    forty_lines ();
    key (ALT ('s'));
    type ("line-12");
    ck_shown ("|/line-12 ");
    ck_shown ("|line-12 ");
    key ('\n');
    ck_assert (!shown ("|/line-12"));
    ck_shown ("|line-12 ");
    ck_assert (!shown ("|line-40 "));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-Shift-S: the output cut down to the rows with a text; F5 all of it again */
START_TEST (test_quick_filter)
{
    open_shell ();
    type ("echo apple pie; echo ber''ry; echo apple tart\r");
    ck_wait_for ("|apple tart ");
    key (ALT ('S'));
    type ("apple");
    ck_shown ("|Filter: apple ");
    /* the first line of the output may be over the line typed: mcterm loses the newline of the
       line now and then, a race of its own */
    ck_shown ("apple pie");
    ck_assert (!shown ("|berry "));
    key ('\n');
    ck_shown ("|apple tart ");
    ck_assert (!shown ("|berry "));
    key (KEY_F (5));
    ck_shown ("|berry ");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F4 on a row found: the rows with its word alone */
START_TEST (test_filter_word)
{
    forty_lines ();
    key (ALT ('s'));
    type ("line-12");
    key ('\n');
    key (KEY_F (4));
    ck_shown ("|line-12 ");
    ck_assert (!shown ("|line-11 "));
    // all the rows again, the last of them on the screen
    key (KEY_F (5));
    ck_shown ("|line-40 ");
    ck_assert (!shown ("|line-12 "));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F6: the screen and what went before it cleared; the prompt stays */
START_TEST (test_clear_all)
{
    forty_lines ();
    key (KEY_F (6));
    ck_assert (!shown ("|line-40 "));
    ck_shown ("|$ ");
    key (KEY_HOME | KEY_M_CTRL);
    ck_assert (!shown ("|line-1 "));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Ctrl-O again: the window hidden, the shell kept; once more: shown as it was */
START_TEST (test_toggle)
{
    open_shell ();
    type ("echo he''llo\r");
    ck_wait_for ("|hello ");
    key (XCTRL ('o'));
    ck_assert (!shown ("|hello "));
    key (XCTRL ('o'));
    ck_shown ("|hello ");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The shell exits: the window says so; Ctrl-O starts a new one in its place */
START_TEST (test_exit)
{
    open_shell ();
    type ("echo he''llo; exit\r");
    ck_wait_for ("[Shell (exited)]");
    ck_shown ("|[ Process exited ]");
    key (XCTRL ('o'));
    if (SHELL_DIR_IN_TITLE)
        ck_wait_for ("[~/work]");
    ck_wait_for ("|$ ");
    ck_assert (!shown ("|hello "));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* --------------------------------------------------------------------------------------------- */

/* the prompt of the terminal is written for readline: a bash built without it, as in the build
   sandbox of nix, shows its \[ \] as they are */
static gboolean
bash_has_readline (void)
{
    const char *argv[] = { "bash", "-c", "type bind", NULL };
    int status = 0;

    if (!g_spawn_sync (NULL, (char **) argv, NULL,
                       G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL
                           | G_SPAWN_STDERR_TO_DEV_NULL,
                       NULL, NULL, NULL, NULL, &status, NULL))
        return FALSE;
    return WIFEXITED (status) && WEXITSTATUS (status) == 0;
}

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    Suite *suite;
    SRunner *runner;
    TCase *tc_core, *tc_bash;
    char *bash = g_find_program_in_path ("bash");
    int failed;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_open);
    tcase_add_test (tc_core, test_cd);
    tcase_add_test (tc_core, test_history);
    tcase_add_test (tc_core, test_search);
    tcase_add_test (tc_core, test_quick_filter);
    tcase_add_test (tc_core, test_filter_word);
    tcase_add_test (tc_core, test_clear_all);
    tcase_add_test (tc_core, test_toggle);
    tcase_add_test (tc_core, test_exit);

    // the same with bash, where there is one
    tc_bash = tcase_create ("Bash");
    tcase_add_checked_fixture (tc_bash, setup_bash, teardown);
    if (bash != NULL && bash_has_readline ())
    {
        tcase_add_test (tc_bash, test_open);
        tcase_add_test (tc_bash, test_cd);
        tcase_add_test (tc_bash, test_exit);
    }
    g_free (bash);

    suite = suite_create (TEST_SUITE_NAME);
    suite_add_tcase (suite, tc_core);
    suite_add_tcase (suite, tc_bash);
    runner = srunner_create (suite);
    srunner_set_log (runner, "-");
    srunner_run_all (runner, CK_ENV);
    failed = srunner_ntests_failed (runner);
    srunner_free (runner);

    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* --------------------------------------------------------------------------------------------- */
