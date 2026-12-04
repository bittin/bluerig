/*
   src/plugins/project - the tree of a project on the screen of the editor, bluerig -D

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

#define TEST_SUITE_NAME "/screen/project"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

/* --------------------------------------------------------------------------------------------- */

/* A project of C: two sources, a header, a directory */
static void
setup (void)
{
    editor_setup ("proj");
    put ("main.c", "#include \"util.h\"\n\nint\nmain (void)\n{\n    return twice (2);\n}\n");
    put ("util.c", "#include \"util.h\"\n\nint\ntwice (int x)\n{\n    return 2 * x;\n}\n");
    put ("util.h", "int twice (int x);\n");
    put ("lib/extra.c", "int extra;\n");
    put ("Makefile", "all:\n\tcc -o prog main.c util.c\n");
}

/* --------------------------------------------------------------------------------------------- */

/* bluerig -D: the editor with the project of the directory */
static void
setup_open (void)
{
    setup ();
    edit_set_startup_option ("debug", top);
    editor_start ();
    // the empty window bluerig starts with has the keys: Alt-T gives them to the tree
    key (ALT ('T'));
}

/* --------------------------------------------------------------------------------------------- */

/* The project a work tree of git: main.c changed since its commit, new.c not in it */
static void
setup_git (void)
{
    char *command;

    setup ();
    g_setenv ("GIT_CONFIG_NOSYSTEM", "1", TRUE);
    command = g_strdup_printf ("cd '%s' && git init -q -b master && git add -A && "
                               "git -c user.name=T -c user.email=t@example.org commit -q -m first",
                               top);
    ck_assert (system (command) == 0);
    g_free (command);
    put ("main.c", "int main (void) { return 0; }\n");
    put ("new.c", "int fresh;\n");
    edit_set_startup_option ("debug", top);
    editor_start ();
    key (ALT ('T'));
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* bluerig -D: the tree of the project at the right, the directories first, the lines of each file
   beside it */
START_TEST (test_open)
{
    ck_shown ("[~/proj]");
    ck_shown ("> lib/");
    ck_shown ("Makefile               2");
    ck_shown ("main.c                 7");
    ck_shown ("util.h                 1");
    ck_assert (!shown ("extra.c"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a ctags of the machine: the outline of a file is made by it */
static gboolean have_ctags = FALSE;

/* --------------------------------------------------------------------------------------------- */

/* Enter on a directory opens it and closes it again */
START_TEST (test_directory)
{
    key ('\n');
    ck_shown ("extra.c");
    key ('\n');
    ck_assert (!shown ("extra.c"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Enter on a file opens it in the editor; its functions show under it in the tree */
START_TEST (test_open_file)
{
    tree_down_to ("main.c");
    key ('\n');
    ck_shown ("[main.c]");
    ck_shown ("return twice (2);");
    // the functions come from a ctags of the machine
    if (have_ctags)
        ck_shown ("main ()");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-A from a source to its header; a file without one says so */
START_TEST (test_alternate)
{
    tree_down_to ("util.c");
    key ('\n');
    ck_shown ("[util.c]");
    key (ALT ('A'));
    ck_shown ("[util.h]");
    ck_shown ("int twice (int x);");
    key (ALT ('A'));
    ck_shown ("[util.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_alternate_none)
{
    tree_down_to ("main.c");
    key ('\n');
    screen_type (T_ENTER);
    key (ALT ('A'));
    ck_shown ("[main.c]");
    ck_assert (!shown ("No header or source"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-P: a file of the project by a part of its name, lib/ included */
START_TEST (test_open_by_name)
{
    screen_type ("extr" T_ENTER);
    key (ALT ('P'));
    ck_shown ("[lib/extra.c]");
    ck_shown ("int extra;");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Ctrl-E: the files opened last, the current one first, the one before it next */
START_TEST (test_recent)
{
    tree_down_to ("main.c");
    key ('\n');
    screen_type ("utilh" T_ENTER);
    key (ALT ('P'));
    ck_shown ("[util.h]");
    screen_type (T_DOWN T_ENTER);
    key (XCTRL ('e'));
    ck_shown ("[main.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-F7: a text in the files of the project, Enter on a line of it opens the file there */
START_TEST (test_find)
{
    screen_type ("2 * x" T_ENTER);
    key (ALT (KEY_F (7)));
    ck_shown ("[util.c]");
    ck_shown ("return 2 * x;");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The same with a grep that knows neither --null nor -I, as busybox has */
START_TEST (test_find_plain_grep)
{
    char *real = g_find_program_in_path ("grep");
    char *up = g_path_get_dirname (top);
    char *bin = g_build_filename (up, "bin", (char *) NULL);
    char *grep = g_build_filename (bin, "grep", (char *) NULL);
    char *script, *path;

    ck_assert (real != NULL);
    script = g_strdup_printf ("#!/bin/sh\nfor a; do case $a in --null|-I) exit 2;; esac; done\n"
                              "exec %s \"$@\"\n",
                              real);
    ck_assert (g_mkdir_with_parents (bin, 0700) == 0);
    ck_assert (g_file_set_contents (grep, script, -1, NULL));
    ck_assert (chmod (grep, 0755) == 0);
    path = g_strdup_printf ("%s:%s", bin, g_getenv ("PATH"));
    g_setenv ("PATH", path, TRUE);
    screen_type ("2 * x" T_ENTER);
    key (ALT (KEY_F (7)));
    ck_shown ("[util.c]");
    ck_shown ("return 2 * x;");
    g_free (path);
    g_free (script);
    g_free (grep);
    g_free (bin);
    g_free (up);
    g_free (real);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-T in the tree hides it, and shows it again */
START_TEST (test_toggle_tree)
{
    key (ALT ('T'));
    ck_assert (!shown ("[~/proj]"));
    key (ALT ('T'));
    ck_shown ("[~/proj]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Enter on a function of the outline goes to its line; Alt-T back into the tree first, the
   file opened has the keys */
START_TEST (test_outline)
{
    tree_down_to ("util.c");
    key ('\n');
    ck_shown ("twice ()");
    key (ALT ('T'));
    key (KEY_DOWN);
    key ('\n');
    ck_shown ("4/8");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The tree says what git says of each file; the title can show the changed ones alone */
START_TEST (test_git_marks)
{
    ck_shown ("[~/proj]--------[\xe2\x89\xa0]");
    ck_shown ("M    main.c");
    ck_shown ("??   new.c");
    ck_shown ("     util.c");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-C, Git status, under the tree: the changes of the work tree, the diff of each in front */
START_TEST (test_git_status)
{
    key (ALT ('C'));
    ck_shown ("Not staged (2)");
    ck_shown ("M main.c");
    ck_shown ("? new.c");
    ck_shown ("+int main (void) { return 0; }");
    // the tree stays
    ck_shown ("[~/proj]");
    key (KEY_DOWN);
    ck_shown ("+int fresh;");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    Suite *suite;
    SRunner *runner;
    TCase *tc_core, *tc_git;
    int failed;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup_open, teardown);
    tcase_add_test (tc_core, test_open);
    tcase_add_test (tc_core, test_directory);
    tcase_add_test (tc_core, test_open_file);
    tcase_add_test (tc_core, test_alternate);
    tcase_add_test (tc_core, test_alternate_none);
    tcase_add_test (tc_core, test_open_by_name);
    tcase_add_test (tc_core, test_recent);
    tcase_add_test (tc_core, test_find);
    tcase_add_test (tc_core, test_find_plain_grep);
    tcase_add_test (tc_core, test_toggle_tree);
    have_ctags = ctags_usable ();
    if (have_ctags)
        tcase_add_test (tc_core, test_outline);

    // the project a work tree of git
    tc_git = tcase_create ("Git");
    tcase_add_checked_fixture (tc_git, setup_git, teardown);
    tcase_add_test (tc_git, test_git_marks);
    tcase_add_test (tc_git, test_git_status);

    suite = suite_create (TEST_SUITE_NAME);
    suite_add_tcase (suite, tc_core);
    // a git of the machine makes the work tree
    {
        char *git = g_find_program_in_path ("git");

        if (git != NULL)
            suite_add_tcase (suite, tc_git);
        g_free (git);
    }
    runner = srunner_create (suite);
    srunner_set_log (runner, "-");
    srunner_run_all (runner, CK_ENV);
    failed = srunner_ntests_failed (runner);
    srunner_free (runner);

    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* --------------------------------------------------------------------------------------------- */
