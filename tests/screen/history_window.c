/*
   The history of the files of the editor on the screen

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

#define TEST_SUITE_NAME "/screen/history"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

/* the file of the positions, where the history of the files is kept */
static char *filepos = NULL;

/* two files in the history of the editor */
static void
setup (void)
{
    char *text;

    editor_setup ("files");
    put ("first.txt", "the first file\n");
    put ("second.txt", "the second file\n");
    filepos = mc_config_get_full_path (MC_FILEPOS_FILE);
    {
        char *dir = g_path_get_dirname (filepos);

        ck_assert (g_mkdir_with_parents (dir, 0700) == 0);
        g_free (dir);
    }
    text = g_strdup_printf ("%s/first.txt 1;0;0\n%s/second.txt 1;4;0\n", top, top);
    ck_assert (g_file_set_contents (filepos, text, -1, NULL));
    g_free (text);
    editor_start ();
}

static void
teardown (void)
{
    g_free (filepos);
    filepos = NULL;
    editor_teardown ();
}

#define T_HOME "\033OH"
#define T_DEL  "\033[3~"

/* --------------------------------------------------------------------------------------------- */

/* File > History, the answers asked for before given */
static void
history (void)
{
    key (KEY_F (9));
    type ("fh");
    ck_assert (answered ());
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* the files of the history listed; the first chosen opens */
START_TEST (test_open)
{
    answer ("/files/second.txt |", T_HOME T_ENTER);
    history ();
    ck_shown ("the first file");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* the letters typed filter the list: the one left opens */
START_TEST (test_filter)
{
    answer ("/files/second.txt |", "sec");
    answer ("History [sec]", T_ENTER);
    history ();
    ck_shown ("the second file");
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Del takes a file out of the history, and the file of the positions keeps the rest */
START_TEST (test_delete)
{
    char *text;

    answer ("/files/second.txt |", T_HOME T_DEL);
    answer ("History", T_F10);
    history ();
    ck_assert (!shown ("the first file"));
    ck_assert (g_file_get_contents (filepos, &text, NULL, NULL));
    ck_assert_msg (strstr (text, "first.txt") == NULL && strstr (text, "second.txt 1;4;0") != NULL,
                   "%s", text);
    g_free (text);
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* no history: no list, nothing opened */
START_TEST (test_empty)
{
    ck_assert (g_unlink (filepos) == 0);
    history ();
    ck_assert (!shown ("History"));
    ck_assert (!shown ("the first file"));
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
    tcase_add_test (tc_core, test_filter);
    tcase_add_test (tc_core, test_delete);
    tcase_add_test (tc_core, test_empty);

    return mctest_run_all (tc_core);
}
