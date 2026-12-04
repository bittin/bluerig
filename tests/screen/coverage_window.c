/*
   The coverage of the editor on the screen: the marks in the gutter of the lines the tests ran
   and of those they did not, the shares in the tree of the project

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

#define TEST_SUITE_NAME "/screen/coverage"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

/* --------------------------------------------------------------------------------------------- */

/* the mark of a line in the gutter, as the terminal of the test has it: the left half of a block */
#define MARK "\xe2\x96\x8c"

/* --------------------------------------------------------------------------------------------- */

/* A project of C with the data of a test that ran: line 5 did not run, 3, 4 and 6 did */
static void
setup (void)
{
    char *main_c, *info;

    editor_setup ("proj");
    put ("main.c", "int\nmain (void)\n{\n    if (0)\n        return 1;\n    return 0;\n}\n");
    put ("Makefile", "all:\n\t@true\n");
    main_c = g_build_filename (top, "main.c", (char *) NULL);
    info = g_strdup_printf ("SF:%s\nDA:3,1\nDA:4,1\nDA:5,0\nDA:6,1\nend_of_record\n", main_c);
    put ("lcov.info", info);
    g_free (info);
    g_free (main_c);
    edit_set_startup_option ("debug", top);
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    editor_teardown ();
}

/* --------------------------------------------------------------------------------------------- */

/* main.c opened from the tree */
static void
open_main (void)
{
    key (ALT ('T'));
    tree_down_to ("main.c");
    key ('\n');
    ck_shown ("[main.c]");
}

/* --------------------------------------------------------------------------------------------- */

/* An item of the menu Project by its hotkey */
static void
project_menu (const char *hotkey)
{
    key (KEY_F (9));
    type ("p");
    type (hotkey);
}

/* --------------------------------------------------------------------------------------------- */

/* The color of the mark of @line, -1 when it has none */
static int
mark_color (int line)
{
    char *text = g_strdup_printf (MARK "%6d ", line);
    int row, col, color;

    color = screen_find (text, &row, &col) ? screen_color (row, col) : -1;
    g_free (text);
    return color;
}

/* --------------------------------------------------------------------------------------------- */

/* the reading of the data, in a process of its own, is over */
static gboolean
line_3_marked (void)
{
    return mark_color (3) >= 0;
}

/* --------------------------------------------------------------------------------------------- */

/* Project > Show/hide coverage and the data read */
static void
show_coverage (void)
{
    project_menu ("v");
    ck_assert (pump (line_3_marked, 10));
}

/* --------------------------------------------------------------------------------------------- */

/* The same project with no data */
static void
setup_no_data (void)
{
    char *info;

    setup ();
    info = g_build_filename (top, "lcov.info", (char *) NULL);
    ck_assert (unlink (info) == 0);
    g_free (info);
}

/* --------------------------------------------------------------------------------------------- */

/* The same project built for coverage and run: the data of gcov in it, no lcov.info */
static void
setup_gcov (void)
{
    char *info, *command;

    setup ();
    info = g_build_filename (top, "lcov.info", (char *) NULL);
    ck_assert (unlink (info) == 0);
    g_free (info);
    // a branch the compiler keeps: line 6 does not run, 2, 5 and 7 do
    put ("main.c",
         "int\nmain (int argc, char **argv)\n{\n    (void) argv;\n    if (argc > 5)\n"
         "        return 1;\n    return 0;\n}\n");
    command = g_strdup_printf ("cd '%s' && cc --coverage -o prog main.c && ./prog", top);
    ck_assert (system (command) == 0);
    g_free (command);
}

/* --------------------------------------------------------------------------------------------- */

/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* The lines that ran one color, the one that did not another; no mark where no code is; the share
   of the file in the tree */
START_TEST (test_show)
{
    open_main ();
    ck_assert (!shown (MARK));
    show_coverage ();
    ck_assert_int_eq (mark_color (4), mark_color (3));
    ck_assert_int_eq (mark_color (6), mark_color (3));
    ck_assert_int_ne (mark_color (5), -1);
    ck_assert_int_ne (mark_color (5), mark_color (3));
    ck_assert_int_eq (mark_color (1), -1);
    ck_assert_int_eq (mark_color (7), -1);
    ck_shown ("main.c           7   75%");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Show/hide again: the marks and the shares go */
START_TEST (test_hide)
{
    open_main ();
    show_coverage ();
    project_menu ("v");
    ck_assert (!shown (MARK));
    ck_assert (!shown ("75%"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A file opened while the coverage is shown gets its marks */
START_TEST (test_open_later)
{
    project_menu ("v");
    ck_wait_for ("75%");
    open_main ();
    ck_assert (pump (line_3_marked, 10));
    ck_assert_int_ne (mark_color (5), mark_color (3));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* New data, Project > Reread coverage: the marks and the share as it says */
START_TEST (test_reread)
{
    char *main_c, *info;

    open_main ();
    show_coverage ();
    main_c = g_build_filename (top, "main.c", (char *) NULL);
    info = g_strdup_printf ("SF:%s\nDA:3,1\nDA:4,1\nDA:5,1\nDA:6,1\nend_of_record\n", main_c);
    put ("lcov.info", info);
    g_free (info);
    g_free (main_c);
    // the last item, Re&read coverage: the hotkey r is taken by &Recent files of project above it
    key (KEY_F (9));
    type ("p");
    key (KEY_END);
    key ('\n');
    ck_wait_for ("main.c           7  100%");
    ck_assert_int_eq (mark_color (5), mark_color (3));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* No data, no profile of the build for coverage: one offered, not made */
START_TEST (test_no_data)
{
    open_main ();
    answer ("no build profile of the project builds for coverage", T_F10);
    project_menu ("v");
    ck_assert (pump (answered, 10));
    ck_assert (!shown (MARK));
    ck_assert (!shown ("Coverage"));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A profile of coverage asked for in a project of make: it has no build directory of its own for
   one, and that is said */
START_TEST (test_no_data_make)
{
    open_main ();
    answer ("no build profile of the project builds for coverage", T_ENTER);
    answer ("Only a build of meson or cmake", T_ENTER);
    project_menu ("v");
    ck_assert (pump (answered, 10));
    ck_assert (!shown (MARK));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

static gboolean
line_2_marked (void)
{
    return mark_color (2) >= 0;
}

/* --------------------------------------------------------------------------------------------- */

/* The data of gcov, read in the project: the line that did not run marked so */
START_TEST (test_gcov)
{
    open_main ();
    project_menu ("v");
    ck_assert (pump (line_2_marked, 10));
    ck_assert_int_eq (mark_color (5), mark_color (2));
    // the closing brace, line 7, is a line of the code or not as the compiler has it
    ck_assert_int_ne (mark_color (6), -1);
    ck_assert_int_ne (mark_color (6), mark_color (2));
    ck_assert_int_eq (mark_color (1), -1);
    ck_assert_int_eq (mark_color (4), -1);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */
/* the plugin reads gcov -t, the output on stdout: gcov 9 and later; gcov 8 does not know it */
static gboolean
gcov_has_stdout (void)
{
    const char *argv[] = { "gcov", "--help", NULL };
    char *out = NULL;
    gboolean has;

    if (!g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH | G_SPAWN_STDERR_TO_DEV_NULL,
                       NULL, NULL, &out, NULL, NULL, NULL))
        return FALSE;
    has = out != NULL && strstr (out, "--stdout") != NULL;
    g_free (out);
    return has;
}

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    Suite *suite;
    SRunner *runner;
    TCase *tc_core, *tc_none, *tc_gcov;
    char *cc, *gcov;
    int failed;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_show);
    tcase_add_test (tc_core, test_hide);
    tcase_add_test (tc_core, test_open_later);
    tcase_add_test (tc_core, test_reread);

    tc_none = tcase_create ("NoData");
    tcase_add_checked_fixture (tc_none, setup_no_data, teardown);
    tcase_add_test (tc_none, test_no_data);
    tcase_add_test (tc_none, test_no_data_make);

    // the data of gcov, where there are a compiler and gcov to make and read it
    tc_gcov = tcase_create ("Gcov");
    tcase_add_checked_fixture (tc_gcov, setup_gcov, teardown);
    cc = g_find_program_in_path ("cc");
    gcov = g_find_program_in_path ("gcov");
    if (cc != NULL && gcov != NULL && gcov_has_stdout ())
        tcase_add_test (tc_gcov, test_gcov);
    g_free (cc);
    g_free (gcov);

    suite = suite_create (TEST_SUITE_NAME);
    suite_add_tcase (suite, tc_core);
    suite_add_tcase (suite, tc_none);
    suite_add_tcase (suite, tc_gcov);
    runner = srunner_create (suite);
    srunner_set_log (runner, "-");
    srunner_run_all (runner, CK_ENV);
    failed = srunner_ntests_failed (runner);
    srunner_free (runner);

    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}
