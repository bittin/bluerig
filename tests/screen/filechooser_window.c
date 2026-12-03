/*
   The dialog that picks a file or a directory, on the screen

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

#define TEST_SUITE_NAME "/screen/filechooser"

#include "tests/mctest.h"

#include "lib/widget/filechooser.h"

#include "tests/screen/editor.h"

static void
setup (void)
{
    editor_setup ("files");
    put ("a.txt", "a\n");
    put ("b.txt", "bb\n");
    put (".hidden", "h\n");
    put ("sub/c.txt", "c\n");
}

static void
teardown (void)
{
    editor_teardown ();
}

#define T_UP    "\033OA"
#define T_CPGUP "\033[5;5~"
#define T_CPGDN "\033[6;5~"
#define T_TAB   "\t"

/* the rows of the list, as the dialog draws them */
#define UP_ROW  "|  ..   "
#define SUB_ROW "|  /sub "
#define A_ROW   "|  a.txt "
#define C_ROW   "|  c.txt "

/* --------------------------------------------------------------------------------------------- */

/* the dialog from @start in @mode, the answers asked for before given; what it chose */
static char *
choose (const char *start, file_chooser_mode_t mode, file_chooser_flags_t flags)
{
    char *chosen;

    chosen = file_chooser_dialog ("Pick", start, NULL, mode, flags);
    ck_assert (answered ());
    return chosen;
}

/* --------------------------------------------------------------------------------------------- */

/* @rel in the directory of the test, as a path */
static char *
in_top (const char *rel)
{
    return g_build_filename (top, rel, (char *) NULL);
}

/* --------------------------------------------------------------------------------------------- */

#define ck_chosen(chosen, rel)                                                                     \
    do                                                                                             \
    {                                                                                              \
        char *want_ = in_top (rel);                                                                \
                                                                                                   \
        ck_assert_ptr_nonnull (chosen);                                                            \
        ck_assert_str_eq ((chosen), want_);                                                        \
        g_free (want_);                                                                            \
        g_free (chosen);                                                                           \
    }                                                                                              \
    while (0)

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the directory listed: .. first, the directories, the files, no hidden one; Enter on a file */
START_TEST (test_open)
{
    char *chosen;

    answer ("|  b.txt ", T_DOWN T_DOWN T_ENTER);
    chosen = choose (top, FILE_CHOOSER_OPEN, 0);
    ck_chosen (chosen, "a.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the dialog starts on the file it is given */
START_TEST (test_start_on_file)
{
    char *start = in_top ("b.txt");
    char *chosen;

    answer ("|  b.txt ", T_ENTER);
    chosen = choose (start, FILE_CHOOSER_OPEN, 0);
    ck_chosen (chosen, "b.txt");
    g_free (start);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Enter on a directory goes into it, on .. back up to the directory it came from */
START_TEST (test_dirs)
{
    char *chosen;

    answer (A_ROW, T_DOWN T_ENTER);
    answer (C_ROW, T_ENTER);
    answer (SUB_ROW, T_ENTER);
    answer (C_ROW, T_DOWN T_ENTER);
    chosen = choose (top, FILE_CHOOSER_OPEN, 0);
    ck_chosen (chosen, "sub/c.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Ctrl-PgUp goes up, Ctrl-PgDn into the directory under the cursor */
START_TEST (test_ctrl_pages)
{
    char *start = in_top ("sub/c.txt");
    char *chosen;

    answer (C_ROW, T_CPGUP);
    answer (A_ROW, T_CPGDN);
    answer (C_ROW, T_DOWN T_ENTER);
    chosen = choose (start, FILE_CHOOSER_OPEN, 0);
    ck_chosen (chosen, "sub/c.txt");
    g_free (start);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* letters narrow the list to the names that have them */
START_TEST (test_filter)
{
    char *chosen;

    answer (A_ROW, "b.t");
    // the cursor on the best of the names left
    answer ("Filter: b.t ", T_ENTER);
    chosen = choose (top, FILE_CHOOSER_OPEN, 0);
    ck_chosen (chosen, "b.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* with the hidden ones, .hidden is there */
START_TEST (test_hidden)
{
    char *chosen;

    answer ("|  .hidden ", T_DOWN T_DOWN T_ENTER);
    chosen = choose (top, FILE_CHOOSER_OPEN, FILE_CHOOSER_HIDDEN);
    ck_chosen (chosen, ".hidden");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Esc: nothing chosen */
START_TEST (test_cancel)
{
    answer (A_ROW, T_F10);
    ck_assert_ptr_null (choose (top, FILE_CHOOSER_OPEN, 0));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* saving over a file asks first: No keeps the dialog, Yes takes the file */
START_TEST (test_save_over)
{
    char *chosen;

    answer (A_ROW, T_DOWN T_DOWN T_ENTER);
    answer ("The file exists. Overwrite it?", "\t" T_ENTER);
    answer (A_ROW, T_ENTER);
    answer ("The file exists. Overwrite it?", T_ENTER);
    chosen = choose (top, FILE_CHOOSER_SAVE, 0);
    ck_chosen (chosen, "a.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* directories chosen: only directories listed; Enter goes into one, OK takes the one listed */
START_TEST (test_dir_mode)
{
    char *chosen;

    answer (SUB_ROW, T_DOWN T_ENTER);
    answer ("|  ..   ", T_TAB T_ENTER);
    chosen = choose (top, FILE_CHOOSER_DIR, 0);
    ck_assert (!g_str_has_suffix (chosen, "a.txt"));
    ck_chosen (chosen, "sub");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the path line, from the list over OK and Cancel: the first letter typed takes its place, and a
   name is in the directory listed */
#define TO_PATH T_TAB T_TAB T_TAB

/* a file not there: an error, unless a new file may be named */
START_TEST (test_typed_missing)
{
    answer (A_ROW, TO_PATH "new.txt" T_ENTER);
    answer ("Cannot stat", T_ENTER);
    answer (A_ROW, T_F10);
    ck_assert_ptr_null (choose (top, FILE_CHOOSER_OPEN, 0));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

START_TEST (test_typed_new)
{
    char *chosen;

    answer (A_ROW, TO_PATH "new.txt" T_ENTER);
    chosen = choose (top, FILE_CHOOSER_OPEN, FILE_CHOOSER_NEW_OK);
    ck_chosen (chosen, "new.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a new file to save to is taken without a question */
START_TEST (test_save_new)
{
    char *chosen;

    answer (A_ROW, TO_PATH "new.txt" T_ENTER);
    chosen = choose (top, FILE_CHOOSER_SAVE, 0);
    ck_chosen (chosen, "new.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a directory typed is listed */
START_TEST (test_typed_dir)
{
    answer (A_ROW, TO_PATH "sub" T_ENTER);
    answer (C_ROW, T_F10);
    ck_assert_ptr_null (choose (top, FILE_CHOOSER_OPEN, 0));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* directories chosen: a file typed is not one */
START_TEST (test_typed_not_dir)
{
    answer (SUB_ROW, TO_PATH "a.txt" T_ENTER);
    answer ("is not a directory", T_ENTER);
    answer (SUB_ROW, T_F10);
    ck_assert_ptr_null (choose (top, FILE_CHOOSER_DIR, 0));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a start that cannot be read: said so, and the current directory listed */
START_TEST (test_missing_start)
{
    char *start = in_top ("gone/deeper/x.txt");

    ck_assert (g_chdir (top) == 0);
    answer ("Cannot read directory contents", T_ENTER);
    answer (A_ROW, T_F10);
    ck_assert_ptr_null (choose (start, FILE_CHOOSER_OPEN, 0));
    g_free (start);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_open);
    tcase_add_test (tc_core, test_start_on_file);
    tcase_add_test (tc_core, test_dirs);
    tcase_add_test (tc_core, test_ctrl_pages);
    tcase_add_test (tc_core, test_filter);
    tcase_add_test (tc_core, test_hidden);
    tcase_add_test (tc_core, test_cancel);
    tcase_add_test (tc_core, test_save_over);
    tcase_add_test (tc_core, test_dir_mode);
    tcase_add_test (tc_core, test_typed_missing);
    tcase_add_test (tc_core, test_typed_new);
    tcase_add_test (tc_core, test_save_new);
    tcase_add_test (tc_core, test_typed_dir);
    tcase_add_test (tc_core, test_typed_not_dir);
    tcase_add_test (tc_core, test_missing_start);

    return mctest_run_all (tc_core);
}
