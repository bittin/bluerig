/*
   The help of the editor on the screen: the window of the help, its links, its nodes, the
   history of what was read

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

#define TEST_SUITE_NAME "/screen/help"

#include "tests/mctest.h"

#include "tests/screen/editor.h"

/* --------------------------------------------------------------------------------------------- */

/* the help as bluerig installs it: the man page and the screens of the help alone, one file */
static char *share = NULL;

static void
setup (void)
{
    char *man = NULL, *screens = NULL, *help, *dir;

    editor_setup ("text");
    ck_assert (g_file_get_contents (TEST_SOURCE_DIR "/doc/man/bluerig.md", &man, NULL, NULL));
    ck_assert (
        g_file_get_contents (TEST_SOURCE_DIR "/doc/hlp/help-screens.md", &screens, NULL, NULL));
    share = g_build_filename (home, "share", (char *) NULL);
    dir = g_build_filename (share, "help", (char *) NULL);
    ck_assert (g_mkdir_with_parents (dir, 0700) == 0);
    help = g_build_filename (dir, "bluerig.md", (char *) NULL);
    {
        char *all = g_strconcat (man, screens, (char *) NULL);

        ck_assert (g_file_set_contents (help, all, -1, NULL));
        g_free (all);
    }
    mc_global.share_data_dir = share;
    g_free (help);
    g_free (dir);
    g_free (screens);
    g_free (man);
    editor_start ();
}

static void
teardown (void)
{
    editor_teardown ();
    g_free (share);
    share = NULL;
}

/* the node the editor opens the help on, and others, by their headings: an entry of the index of
   the same name is further from the frame */
#define EDITOR_NODE "| The bluerig editor "
#define KEYS_NODE   "| Redefine key bindings "
#define INDEX_NODE  "| Topics: "
#define HELP_NODE   "| How to use help "

/* the keys of the help window, as the terminal sends them */
#define H_F1   "\033OP"
#define H_F2   "\033OQ"
#define H_F3   "\033OR"
#define H_HOME "\033OH"
#define H_END  "\033OF"

/* --------------------------------------------------------------------------------------------- */

/* F1 and the answers asked for before: the help gone at the end */
static void
help (void)
{
    key (KEY_F (1));
    ck_assert (answered ());
    ck_assert (!shown ("Help ---"));
}

/* --------------------------------------------------------------------------------------------- */
/*** tests ***************************************************************************************/
/* --------------------------------------------------------------------------------------------- */

/* F1 in the editor: the node of the editor; F10 leaves */
START_TEST (test_open)
{
    answer (EDITOR_NODE, T_F10);
    help ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F2: the index of the help; Enter on a topic, F3 back to the index */
START_TEST (test_index)
{
    answer (EDITOR_NODE, H_F2);
    answer (INDEX_NODE, T_ENTER);
    answer ("| DESCRIPTION ", H_F3);
    answer (INDEX_NODE, T_F10);
    help ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* Tab to the first link, Enter follows it; F3 back */
START_TEST (test_link)
{
    answer (EDITOR_NODE, "\t" T_ENTER);
    answer (KEYS_NODE, H_F3);
    answer (EDITOR_NODE, T_F10);
    help ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* n the next node, p the one before */
START_TEST (test_nodes)
{
    answer (EDITOR_NODE, "n");
    answer (KEYS_NODE, "p");
    answer (EDITOR_NODE, T_F10);
    help ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* End: the end of the node; Home its top again */
START_TEST (test_scroll)
{
    answer (EDITOR_NODE, H_END);
    answer ("| See also:  Menus ", H_HOME);
    answer (EDITOR_NODE, T_F10);
    help ();
}
END_TEST

/* --------------------------------------------------------------------------------------------- */

/* F1 in the help: how to use it; F3 back */
START_TEST (test_help_on_help)
{
    answer (EDITOR_NODE, H_F1);
    answer (HELP_NODE, H_F3);
    answer (EDITOR_NODE, T_F10);
    help ();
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
    tcase_add_test (tc_core, test_index);
    tcase_add_test (tc_core, test_link);
    tcase_add_test (tc_core, test_nodes);
    tcase_add_test (tc_core, test_scroll);
    tcase_add_test (tc_core, test_help_on_help);

    return mctest_run_all (tc_core);
}
