/*
   src/plugins/build - the build of a project on the screen of the editor, bluerig -D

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

#define TEST_SUITE_NAME "/screen/build"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

/* --------------------------------------------------------------------------------------------- */

/* the windows of text, a module of its own in bluerig, built into the test */
const mc_editor_plugin_t *mc_editor_plugin_register (void);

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
    // a build that fails as gcc does, without a compiler
    put ("Makefile",
         "all:\n"
         "\t@echo 'main.c: In function main:'\n"
         "\t@echo 'main.c:6:12: error: y undeclared'\n"
         "\t@echo 'util.c:4:1: warning: unused x'\n"
         "\t@exit 1\n");
}

/* --------------------------------------------------------------------------------------------- */

/* bluerig -D: the editor with the project of the directory */
static void
setup_open (void)
{
    setup ();
    edit_set_startup_option ("debug", top);
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    editor_start ();
}

/* --------------------------------------------------------------------------------------------- */

/* bluerig -D on a project of meson, no directory of it set up */
static void
setup_meson (void)
{
    char *makefile;

    setup ();
    makefile = g_build_filename (top, "Makefile", (char *) NULL);
    ck_assert (unlink (makefile) == 0);
    g_free (makefile);
    put ("meson.build", "project('t', 'c')\nexecutable('prog', 'main.c', 'util.c')\n");
    edit_set_startup_option ("debug", top);
    (void) mc_editor_plugin_add (mc_editor_plugin_register ());
    editor_start ();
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

/* Alt-B builds: the list of the errors and the warnings, at the bottom */
START_TEST (test_build_fails)
{
    key (ALT ('B'));
    ck_wait_for ("The build failed. Errors: 1, warnings: 1.");
    ck_shown ("[Build: ., make, not set up]");
    ck_shown ("Error main.c 6: y undeclared");
    ck_shown ("Warning util.c 4: unused x");
    ck_shown ("The output of the compiler:");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* A build that goes through says so */
START_TEST (test_build_ok)
{
    put ("Makefile", "all:\n\t@echo compiled\n");
    key (ALT ('B'));
    ck_wait_for ("Built. Warnings: 0.");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-J to the next error, to the line in its file, the mark of the error beside it; Alt-K
   back */
START_TEST (test_next_error)
{
    put ("Makefile",
         "all:\n"
         "\t@echo 'main.c:6:12: error: y undeclared'\n"
         "\t@echo 'util.c:4:1: warning: unused x'\n"
         "\t@echo 'util.c:6:5: error: z undeclared'\n"
         "\t@exit 1\n");
    key (ALT ('B'));
    ck_wait_for ("The build failed. Errors: 2, warnings: 1.");
    key (ALT ('J'));
    ck_shown ("[main.c]");
    ck_shown ("6/8");
    ck_shown ("\xc3\x97     6      return twice (2);");
    key (ALT ('J'));
    ck_shown ("[util.c]");
    ck_shown ("6/8");
    key (ALT ('K'));
    ck_shown ("[main.c]");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* No error: Alt-J goes to the warnings */
START_TEST (test_next_warning)
{
    put ("Makefile", "all:\n\t@echo 'util.c:4:1: warning: unused x'\n");
    key (ALT ('B'));
    ck_wait_for ("Built. Warnings: 1.");
    key (ALT ('J'));
    ck_shown ("[util.c]");
    ck_shown ("4/8");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* The command of .bluerig/project.ini is the one run */
START_TEST (test_project_command)
{
    put (".bluerig/project.ini", "[project]\nlanguage=c\ncommand=echo 'from the project'\n");
    key (ALT ('B'));
    ck_wait_for ("Built.");
    ck_shown ("from the project");
}
END_TEST

/* A project of meson with no profile of the build: the command asked for, the one given run */
START_TEST (test_meson_asks)
{
    screen_type ("echo asked" T_ENTER);
    key (ALT ('B'));
    ck_wait_for ("Built.");
    ck_shown ("asked");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    Suite *suite;
    SRunner *runner;
    TCase *tc_core, *tc_meson;
    int failed;

    // a Makefile that prints what gcc does
    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup_open, teardown);
    tcase_add_test (tc_core, test_build_fails);
    tcase_add_test (tc_core, test_build_ok);
    tcase_add_test (tc_core, test_next_error);
    tcase_add_test (tc_core, test_next_warning);
    tcase_add_test (tc_core, test_project_command);

    // a project of meson
    tc_meson = tcase_create ("Meson");
    tcase_add_checked_fixture (tc_meson, setup_meson, teardown);
    tcase_add_test (tc_meson, test_meson_asks);

    suite = suite_create (TEST_SUITE_NAME);
    suite_add_tcase (suite, tc_core);
    suite_add_tcase (suite, tc_meson);
    runner = srunner_create (suite);
    srunner_set_log (runner, "-");
    srunner_run_all (runner, CK_ENV);
    failed = srunner_ntests_failed (runner);
    srunner_free (runner);

    return failed == 0 ? EXIT_SUCCESS : EXIT_FAILURE;
}

/* --------------------------------------------------------------------------------------------- */
