/*
   The completion of an input line on the screen: the list of the matches, narrowed as characters
   are typed and widened as they are taken away, looked up again, left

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

#define TEST_SUITE_NAME "/screen/complete"

#include "tests/mctest.h"

#include <signal.h>
#include <unistd.h>

#include "lib/widget.h"

#include "tests/screen/screen.h"

/* --------------------------------------------------------------------------------------------- */

/* the keys of the terminal of the test, read by the list of the matches, which runs on its own */
#define T_LEFT    "\033OD"
#define T_BS      "\177"
#define T_ALT_TAB "\033\t"

static WDialog *dlg;
static WInput *in;
static char *dir, *start_dir;

/* --------------------------------------------------------------------------------------------- */

static void
make (const char *name)
{
    char *path = g_build_filename (dir, name, (char *) NULL);

    if (g_str_has_suffix (name, "/"))
        ck_assert_int_eq (g_mkdir_with_parents (path, 0755), 0);
    else
        ck_assert (g_file_set_contents (path, "", 0, NULL));
    g_free (path);
}

/* --------------------------------------------------------------------------------------------- */

/* A list nobody answers waits for a key for ever: the screen it shows, and the end */
static void
hung (int sig)
{
    int row;

    (void) sig;
    fprintf (stderr, "the test hangs: the screen\n");
    for (row = 0; row < 24; row++)
    {
        char *line = screen_row (row);

        fprintf (stderr, "%2d|%s\n", row, line);
        g_free (line);
    }
    abort ();
}

/* --------------------------------------------------------------------------------------------- */

static void
setup (void)
{
    screen_open (24, 80);
    start_dir = g_get_current_dir ();
    dir = g_dir_make_tmp ("bluerig-complete-XXXXXX", NULL);
    ck_assert_ptr_nonnull (dir);
    ck_assert_int_eq (chdir (dir), 0);
    make ("alpha.txt");
    make ("alpine.sh");
    make ("albums/");
    make ("beta");
    // "a" alone has no more in common than itself
    make ("axe");
    make ("\xd1\x91lka");
    mc_global.widget.show_all_if_ambiguous = TRUE;
    // a list that waits for keys nobody types ends the test
    signal (SIGALRM, hung);
    alarm (10);
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    const char *argv[] = { "rm", "-rf", dir, NULL };

    alarm (0);
    if (dlg != NULL)
    {
        dlg_run_done (dlg);
        widget_destroy (WIDGET (dlg));
        dlg = NULL;
    }
    ck_assert_int_eq (chdir (start_dir), 0);
    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free (dir);
    g_free (start_dir);
    screen_close ();
}

/* --------------------------------------------------------------------------------------------- */

/* A dialog with an input line at @row of the screen that holds @text, its cursor at the end */
static void
line_open (int row, const char *text)
{
    dlg = dlg_create (TRUE, 0, 0, 24, 80, WPOS_KEEP_DEFAULT, FALSE, dialog_colors, NULL, NULL, NULL,
                      NULL);
    in = input_new (row, 2, input_colors, 40, text, NULL, INPUT_COMPLETE_FILENAMES);
    group_add_widget (GROUP (dlg), in);
    dlg_init (dlg);
}

/* --------------------------------------------------------------------------------------------- */

/* the line completed with @keys typed in the list of the matches that comes */
static const char *
complete (const char *keys)
{
    screen_type (keys);
    input_complete (in);
    return input_get_ctext (in);
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* one match: the line completed with no list */
START_TEST (test_one)
{
    line_open (10, "be");
    ck_assert_str_eq (complete (""), "beta");
    ck_assert_ptr_null (in->completions);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no match: the line stays */
START_TEST (test_none)
{
    line_open (10, "zz");
    ck_assert_str_eq (complete (""), "zz");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the list of the matches: Enter takes the first, they are in order */
START_TEST (test_enter)
{
    line_open (10, "al");
    ck_assert_str_eq (complete ("\r"), "albums/");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Left leaves the list and the line as it was */
START_TEST (test_left)
{
    line_open (10, "al");
    ck_assert_str_eq (complete (T_LEFT), "al");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* characters narrow the list, the one match left is the answer */
START_TEST (test_narrow)
{
    line_open (10, "al");
    ck_assert_str_eq (complete ("pi"), "alpine.sh");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a character of no match is not taken */
START_TEST (test_no_match_char)
{
    line_open (10, "al");
    ck_assert_str_eq (complete ("pz" T_LEFT), "alp");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Backspace after a character widens the list again: all three come back */
START_TEST (test_widen)
{
    line_open (10, "al");
    ck_assert_str_eq (complete ("p" T_BS "\r"), "albums/");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Backspace at what was typed takes a character of the line and looks up again: the list of
   what "a" matches */
START_TEST (test_backspace_again)
{
    line_open (10, "al");
    ck_assert_str_eq (complete (T_BS T_LEFT), "a");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Alt-Tab in the list looks up again for what is typed by then; at once it does nothing */
START_TEST (test_complete_again)
{
    line_open (10, "al");
    ck_assert_str_eq (complete (T_ALT_TAB "p" T_ALT_TAB "h"), "alpha.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* nothing typed: the first character looks up its own matches; Backspace of nothing leaves */
START_TEST (test_empty)
{
    line_open (10, "");
    ck_assert_str_eq (complete ("alph"), "alpha.txt");
    input_assign_text (in, "");
    ck_assert_str_eq (complete (T_BS), "");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a character of two bytes, given one byte at a time */
START_TEST (test_multibyte)
{
    line_open (10, "");
    ck_assert_str_eq (complete ("\xd1\x91"), "\xd1\x91lka");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the list below a line near the top, above a line near the bottom */
START_TEST (test_places)
{
    line_open (1, "al");
    ck_assert_str_eq (complete ("p\r"), "alpha.txt");
    dlg_run_done (dlg);
    widget_destroy (WIDGET (dlg));
    line_open (22, "al");
    ck_assert_str_eq (complete ("p\r"), "alpha.txt");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_one);
    tcase_add_test (tc_core, test_none);
    tcase_add_test (tc_core, test_enter);
    tcase_add_test (tc_core, test_left);
    tcase_add_test (tc_core, test_narrow);
    tcase_add_test (tc_core, test_no_match_char);
    tcase_add_test (tc_core, test_widen);
    tcase_add_test (tc_core, test_backspace_again);
    tcase_add_test (tc_core, test_complete_again);
    tcase_add_test (tc_core, test_empty);
    tcase_add_test (tc_core, test_multibyte);
    tcase_add_test (tc_core, test_places);

    return mctest_run_all (tc_core);
}
