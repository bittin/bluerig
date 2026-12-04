/*
   The window that chooses a codepage on the screen: chosen by its hotkey, by Enter, no
   translation, cancelled; the codepage set, or the error of one that iconv does not know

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

#define TEST_SUITE_NAME "/screen/codepage"

#include "tests/mctest.h"

#include <signal.h>
#include <unistd.h>

#include "lib/charsets.h"
#include "lib/widget.h"

#include "src/selcodepage.h"
#include "src/setup.h"

#include "tests/screen/screen.h"

/* --------------------------------------------------------------------------------------------- */

#define T_F10   "\033[21~"
#define T_ENTER "\r"

/* eleven codepages: the last has the hotkey a; iconv knows no NO-SUCH-CHARSET */
static const char charsets[] = "KOI8-R\tKOI8-R\n"
                               "CP1251\tWindows 1251\n"
                               "CP866\tDOS 866\n"
                               "ISO-8859-1\tISO 8859-1\n"
                               "ISO-8859-2\tISO 8859-2\n"
                               "ISO-8859-5\tISO 8859-5\n"
                               "ISO-8859-15\tISO 8859-15\n"
                               "CP1252\tWindows 1252\n"
                               "CP437\tDOS 437\n"
                               "UTF-8\tUTF-8\n"
                               "NO-SUCH-CHARSET\tNowhere\n";

static char *dir;

/* --------------------------------------------------------------------------------------------- */

/* A window nobody answers waits for a key for ever */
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
    char *path;

    screen_open (24, 80);
    dir = g_dir_make_tmp ("bluerig-codepage-XXXXXX", NULL);
    ck_assert_ptr_nonnull (dir);
    path = g_build_filename (dir, "charsets", (char *) NULL);
    ck_assert (g_file_set_contents (path, charsets, -1, NULL));
    g_free (path);
    mc_global.share_data_dir = dir;
    mc_global.sysconfig_dir = dir;
    load_codepages_list ();
    ck_assert_uint_eq (codepages->len, 11);
    mc_global.display_codepage = get_codepage_index ("UTF-8");
    mc_global.source_codepage = mc_global.display_codepage;
    default_source_codepage = 0;
    signal (SIGALRM, hung);
    alarm (10);
}

/* --------------------------------------------------------------------------------------------- */

static void
teardown (void)
{
    const char *argv[] = { "rm", "-rf", dir, NULL };

    alarm (0);
    free_codepages_list ();
    (void) g_spawn_sync (NULL, (char **) argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL,
                         NULL, NULL);
    g_free (dir);
    screen_close ();
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* a digit and a letter choose the codepage they stand for, - no translation */
START_TEST (test_hotkeys)
{
    screen_type ("2");
    ck_assert_int_eq (select_charset (-1, -1, 0), 2);
    screen_type ("a");
    ck_assert_int_eq (select_charset (-1, -1, 0), 10);
    screen_type ("-");
    ck_assert_int_eq (select_charset (10, 20, 0), SELECT_CHARSET_NO_TRANSLATE);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Enter takes the current one, the one given; no translation given is the first row; F10
   cancels */
START_TEST (test_enter_and_cancel)
{
    screen_type (T_ENTER);
    ck_assert_int_eq (select_charset (-1, -1, 3), 3);
    screen_type (T_ENTER);
    ck_assert_int_eq (select_charset (-1, -1, SELECT_CHARSET_NO_TRANSLATE),
                      SELECT_CHARSET_NO_TRANSLATE);
    screen_type (T_F10);
    ck_assert_int_eq (select_charset (-1, -1, 3), SELECT_CHARSET_CANCEL);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the codepage chosen becomes the default one and the one of the files; cancelled, none
   changes */
START_TEST (test_select)
{
    screen_type ("1");
    ck_assert (do_select_codepage ());
    ck_assert_int_eq (default_source_codepage, 1);
    ck_assert_int_eq (mc_global.source_codepage, 1);

    screen_type (T_F10);
    ck_assert (!do_select_codepage ());
    ck_assert_int_eq (default_source_codepage, 1);
    ck_assert_int_eq (mc_global.source_codepage, 1);

    screen_type ("-");
    ck_assert (do_select_codepage ());
    ck_assert_int_eq (mc_global.source_codepage, SELECT_CHARSET_NO_TRANSLATE);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* a codepage iconv does not know: its error shown, answered, and FALSE */
START_TEST (test_unknown)
{
    screen_type (T_ENTER);
    ck_assert (!do_set_codepage (10));
    ck_assert_int_eq (mc_global.source_codepage, 10);
    ck_assert (do_set_codepage (get_codepage_index ("UTF-8")));
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

int
main (void)
{
    TCase *tc_core;

    tc_core = tcase_create ("Core");
    tcase_add_checked_fixture (tc_core, setup, teardown);
    tcase_add_test (tc_core, test_hotkeys);
    tcase_add_test (tc_core, test_enter_and_cancel);
    tcase_add_test (tc_core, test_select);
    tcase_add_test (tc_core, test_unknown);

    return mctest_run_all (tc_core);
}
